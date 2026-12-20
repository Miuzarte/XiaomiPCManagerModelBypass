# 小米电脑管家 6.0.0.39 兼容安装 DLL 劫持

针对 `XiaomiPCManager_dev_6.0.0.39.exe` 的兼容性校验分析与代理 DLL 源码。目标是让不在 `support_tm_list` 中的自有小米笔记本通过安装器校验，同时尽量不触发按新机型匹配的专属驱动动作。

## 当前状态

- 目标笔记本已完成安装。安装进度曾在 **99%** 长时间停留，同时有一个线程满载；继续等待后安装完成。该阶段可能是在做耗时的解压或校验，不一定是死锁。遇到类似现象先留足时间；确实长期不结束时再用 [挂起现场采集脚本](tools/collect_hang.ps1)。
- 发布版在当前台式机上实际运行到可安装界面，探针版确认真实安装器内 `GetPCModel()` 返回白名单机型 `TM2425`。本机截图只保留在本地，不纳入仓库。
- 台式机只验证到可安装界面，没有点击安装；目标笔记本的完成状态来自操作者反馈。验证摘要见 [docs/verification.md](docs/verification.md)。

## 仓库内容

| 路径 | 内容 |
| --- | --- |
| [src/carrier.c](src/carrier.c) | 代理主体：加载旧核心、替换 WMI 跳板、伪装字段、禁用旧 WMI 后处理、可选调试日志 |
| [src/version_exports.c](src/version_exports.c) | 加载 `System32\version.dll` 并填写 17 个真实函数指针 |
| [src/version_stubs.S](src/version_stubs.S) | 17 个 `VERSION.dll` 导出的汇编跳转桩 |
| [src/version.def](src/version.def) | 对应导出名和序号 |
| [src/debug_probes.c](src/debug_probes.c) | 仅调试构建使用的校验函数入口探针 |
| [tools/build-release.sh](tools/build-release.sh) | 用本机旧核心 DLL 生成发布版 |
| [tools/test_version_carrier.cpp](tools/test_version_carrier.cpp) | 检查 `VERSION.dll` 转发与核心加载的测试程序 |
| [tools/collect_hang.ps1](tools/collect_hang.ps1) | 管理员 PowerShell 采集安装器线程 CPU、dump、ETW、日志 |
| [tools/HANG_DIAGNOSIS_zh.md](tools/HANG_DIAGNOSIS_zh.md) | 现场采集、WinDbg dump 分析与远程调试说明 |
| [docs/verification.md](docs/verification.md) | 脱敏后的动态验证记录 |

仓库不包含以下材料：

- 原始或旧版小米安装器、`wtsapi32.dll` 等第三方二进制；
- 编译生成的 `VERSION.dll`、`xpm_core.dll` 和兼容包；
- IDA 数据库、完整机器日志、dump、ETW 文件。

这些材料涉及大文件、厂商二进制或个人机器信息，只保留在本地，并已列入 `.gitignore`。需要本地构建时，请使用你自己合法取得的对应版本 DLL。

## 原理摘要

旧更新缓存里的 `wtsapi32.dll` 确实在做兼容性绕过：

- 钩住 `wbem\fastprox.dll` 的 `CWbemObject::Get`，把 `Win32_BaseBoard.Manufacturer` 改成 `TIMI`、`Product` 改成 `TM2111`；
- 钩住 `RegQueryValueExA`，让 `CurrentBuildNumber` 返回 `22623`；
- 它不修改 `Win32_ComputerSystem.Model`，仅适用于旧版安装器的校验逻辑。

直接沿用旧 DLL 在新版上有两个问题：

1. 新版安装器只延迟加载 `WTSAPI32.dll`，校验前不会调用相关函数；同目录的 `wtsapi32.dll` 根本没有进入进程。
2. 新版 `GetPCModel()` 对小米设备先读取 `Win32_BaseBoard.Product`。该值以大写 `TM` 开头时直接返回它，否则才改用 `Win32_ComputerSystem.Model`。旧值 `TM2111` 会直接返回并落选 6.0 白名单。

最终方案使用安装器启动时静态加载的 `VERSION.dll` 作为载体。它加载未修改的旧 DLL（改名为 `xpm_core.dll`），接管旧 WMI 回调并直接返回：

| 属性 | 返回给安装器的值 |
| --- | --- |
| `Win32_BaseBoard.Manufacturer` | `TIMI` |
| `Win32_BaseBoard.Product` | `TIMI-PC` |
| `Win32_ComputerSystem.Manufacturer` | `TIMI` |
| `Win32_ComputerSystem.Model` | `TM2425` |
| `RegQueryValueExA(CurrentBuildNumber)` | `22623` |
| 其他 WMI 属性 | 保持真实值 |

`TIMI-PC` 是故意选择的非 `TM` 诱饵值，使 `GetPCModel()` 改用 `ComputerSystem.Model=TM2425`。`TM2425` 来自安装器配置 JSON 的 `support_tm_list`：

```text
TM2424, TM2425, TM2426, TM2429, TM2430
```

安装器最终阶段用 `BI_MatchProductModel` 判断是否处理新机型专属驱动，它读取的是 `CSetupHandler` 构造时缓存的 `BaseBoard.Product=TIMI-PC`，因此不会匹配 `XiaomiEcIo.sys`、`VirtualFileSystem2.sys` 等列表。安装器仍有正常安装动作，本项目没有审计全部负载，也不保证所有机型功能可用。

最终 DLL 的实现细节：

1. `VERSION.dll` 从同目录加载 `xpm_core.dll`；旧核心安装注册表钩子和原始 WMI 钩子。
2. 旧核心在 `RVA 0x8538` 保存原 `CWbemObject::Get` 跳板。代理把它指向自己的包装函数，所有 WMI 伪造在返回前直接完成。
3. 旧核心在 `RVA 0x30F4` 的后处理会把 `Product` 覆盖回 `TM2111`。代理只在内存中把该函数入口首字节改成 `ret`，磁盘上的 `xpm_core.dll` 保持原样；注册表钩子继续生效。
4. 加载独立系统 `version.dll` 副本，17 个导出经函数表转发到真实实现，避免代理递归调用自己。

## 本地构建

要求：

- Windows x64；
- MinGW-w64 GCC/G++；
- 自行取得的旧版 `wtsapi32.dll`，SHA-256 应为 `c046c20fcf416d40f29aba30e105602dd1037b9099477d0079c7e416ae8884d1`；脚本会校验这个值。

在 Git Bash 或类似 shell 中：

```bash
LEGACY_CORE_DLL="/path/to/old/wtsapi32.dll" ./tools/build-release.sh
```

输出：

```text
output/VERSION.dll    新代理
output/xpm_core.dll   旧 DLL 的原样副本，只改文件名
```

也可以手动执行：

```bash
mkdir -p output
cp "/path/to/old/wtsapi32.dll" output/xpm_core.dll
x86_64-w64-mingw32-gcc -shared -s -O2 -Wall -Wextra -Wpedantic \
  -o output/VERSION.dll \
  src/carrier.c src/version_exports.c src/version_stubs.S src/version.def \
  -loleaut32 -Wl,--no-insert-timestamp
```

只有定义 `XPM_DEBUG_LOG` 并链接 `src/debug_probes.c` 才会启用日志和入口探针。发布版不包含这些路径。

## 使用方法

1. 新建临时目录，例如 `C:\Temp\Xpm6\`。
2. 把未修改的 `XiaomiPCManager_dev_6.0.0.39.exe` 和构建出的 `VERSION.dll`、`xpm_core.dll` 放到同一目录，文件名不能改。
3. 运行该目录中的安装器。机型检查完成后应显示可安装界面。
4. 如果进度停在 99% 且一个线程满载，先等待较长时间；目标笔记本是在继续等待后完成的。
5. 安装完成后删除整个临时目录，尤其是两个 DLL。

不要把 DLL 放到 `System32`、系统更新缓存或已安装的电脑管家目录。只使用 `VERSION.dll` 作为代理载体，不再使用旧方案尝试中的 `wtsapi32.dll`。

## 风险与限制

- 两个产物均未签名，行为包含进程内 API 钩子和硬件信息伪造。安全软件可能拦截或隔离。不要为运行它而关闭全局实时保护。
- 旧核心会把进程内 `CurrentBuildNumber` 伪造成 `22623`，低于 `19042` 的系统会连同版本门槛一起绕过，兼容性无保证。
- 发布方案绑定 `6.0.0.39` 和旧 `4.5.0.2015` DLL。新版若改变静态导入、白名单、WMI 查询或加载方式，需要重新分析。
- 本仓库用于研究自己设备上的兼容性问题。不要将修改后的安装器或代理用于绕过他人的授权、访问控制或安全边界。

## 反汇编线索

安装器是有效签名的 x64 PE，主要函数：

| RVA | 作用 |
| --- | --- |
| `0xBFFF0` | 读取 `CurrentBuildNumber`，检查 `>= 19042` |
| `0xB7F60` | 检查已安装版本的更新情况 |
| `0x92BB0` | 功能/网络类型查询 |
| `0xC4110` | `GetPCModel()` |
| `0xC4B80` | `BI_MatchProductModel` |
| `0xD3C70` | `CSetupHandler` 构造，缓存 `BaseBoard.Product` 等字段 |
| `0xE6ED0` | WMI 字段查询辅助函数 |

旧核心关键位置：

| 偏移 | 作用 |
| --- | --- |
| `0x30F4` | 原 WMI 后处理，覆写 `Product=TM2111` |
| `0x8538` | 保存 `CWbemObject::Get` 跳板指针的槽位 |
| `0x17BC` / `0x1B20` | 旧内联钩子引擎的安装与启用函数 |

诊断与验证详见 [docs/verification.md](docs/verification.md) 和 [tools/HANG_DIAGNOSIS_zh.md](tools/HANG_DIAGNOSIS_zh.md)。
