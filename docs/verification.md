# 验证记录

本文件是脱敏摘要。原始诊断日志含有本机用户名、硬件序列号等标识，因此不纳入版本库。

## 1. 旧 DLL 的静态检查

样本来自本机旧更新缓存，文件名 `wtsapi32.dll`，SHA-256：

```text
c046c20fcf416d40f29aba30e105602dd1037b9099477d0079c7e416ae8884d1
```

PE32+ x64，69 个命名导出，无证书表。关键行为：

- `DllMain` 动态加载系统 `wtsapi32.dll` 并填写代理表。
- 加载 `wbem\fastprox.dll`，钩住 `CWbemObject::Get`。
- 成功后读取 `__CLASS`，仅对 `Win32_BaseBoard` 的 `Product` 和 `Manufacturer` 返回伪造 BSTR：`TM2111`、`TIMI`。
- 钩住 `RegQueryValueExA`，对 `CurrentBuildNumber` 返回 `"22623"`。
- 静态导入和代码路径中未见网络、落盘持久化逻辑。

## 2. WTS 方案为什么没有加载

安装器导入表把 `WTSAPI32.dll` 放在 **Delay Load Imports**，只涉及 `WTSFreeMemory`、`WTSQueryUserToken`、`WTSEnumerateSessionsW`。

把调试版 `wtsapi32.dll` 放在真实安装器副本同目录并以管理员权限运行后，没有生成 `DllMain` 日志。这说明校验前延迟加载尚未触发，代理没有进入进程。

`VERSION.dll` 位于安装器的静态导入表，运行时被实际加载。调试日志确认：

```text
DllMain attach
load_core     C:\Temp\xpm6test\xpm_core.dll
attach ok
load real VERSION.dll     C:\WINDOWS\system32\version.dll
VERSION forwarders ready
```

## 3. 载体与非管理员转发测试

`tools/test_version_carrier.cpp` 静态导入版本 API，在只放 `VERSION.dll` 与 `xpm_core.dll` 的目录运行。脱敏结果：

```text
VERSION module=[...\VERSION.dll]
xpm_core handle=非空
GetFileVersionInfoSizeW(installer)=1484
GetFileVersionInfoW=1
VerQueryValueW=1 fixed_size=52 signature=0xfeef04bd version=6.0.0.39
Registry CurrentBuildNumber status=0 value=[22623]
```

检查导出表，代理具有与系统 `VERSION.dll` 一致的 17 个命名函数，序号 1–17。真实 `version.dll` 从 `System32` 以完整路径单独加载，函数调用转发正常。

## 4. 真实安装器中的 WMI 与分支实测

本机基准（非小米设备）：

```text
Win32_BaseBoard.Manufacturer = Micro-Star International Co., Ltd.
Win32_BaseBoard.Product      = MAG B550M MORTAR WIFI (MS-7C94)
Win32_ComputerSystem.Model   = MS-7C94
CurrentBuildNumber           = 26100
```

### 发现 1：`TM2111` 会直接返回并落选

早期方案只让 `ComputerSystem.Model=TM2425`，仍停在“暂不支持本设备”。在真实安装器进程中加入函数入口探针后：

```text
PROBE sub_1400BFFF0 os_build      true
PROBE sub_1400B7F60 newer_version false
PROBE sub_140092BB0 network_type  true
PROBE GetPCModel result           TM2111
```

静态反汇编 `0x1400C4500` 附近显示：取 `Product` 的前两个字符与 `L"TM"` 比较，匹配时保留 `Product`，不匹配时才读取 `Win32_ComputerSystem.Model`。这与旧方案预期相反。

### 发现 2：旧 WMI 后处理会覆写代理的诱饵值

旧核心在调用原 `CWbemObject::Get` 后还会执行 `RVA 0x30F4`，把 `BaseBoard.Product` 重写为 `TM2111`。最终代理在返回前直接写入所有字段，并在内存中把旧后处理首字节改成 `ret`。磁盘上的旧核心文件不改。

最终发布版行为：

| 查询 | 结果 |
| --- | --- |
| `Win32_BaseBoard.Manufacturer` | `TIMI` |
| `Win32_BaseBoard.Product` | `TIMI-PC` |
| `Win32_ComputerSystem.Manufacturer` | `TIMI` |
| `Win32_ComputerSystem.Model` | `TM2425` |
| `Win32_BaseBoard.SerialNumber` | 真实值，未改 |
| `RegQueryValueExA(CurrentBuildNumber)` | `22623` |

修正后的调试探针记录：

```text
attach ok; legacy post-handler disabled
WMI spoof applied ... TIMI
WMI spoof applied ... TIMI
WMI spoof applied ... TIMI-PC
WMI spoof applied ... TM2425
PROBE GetPCModel result ... TM2425
```

此时真实安装器界面变为可安装状态。本机截图只保留在本地 `docs/images`，该目录不纳入版本库。

本机实际完成检查的发布版 `VERSION.dll` SHA-256：

```text
94f137ba6ae7ac3c330f3a9c870f8f3ab93e0f5ef7ec7987761b3d7a0ebb8bb5
```

重新编译可能因工具链版本与编译路径不同而产生不同二进制哈希；旧核心必须是上文校验和对应的 4.5.0.2015 版本。匹配的是代码行为，不是发布的二进制字节。

## 5. 白名单与驱动条件

安装器主文件覆盖区偏移 `0xB9A820` 处是明文 JSON 配置。其中：

```text
support_tm_list = TM2424, TM2425, TM2426, TM2429, TM2430
```

最终阶段按机型决定动作的 `BI_MatchProductModel` 比较的是 `CSetupHandler` 构造时缓存的 `BaseBoard.Product`，不是 `GetPCModel()` 的返回值。因此诱饵值 `TIMI-PC` 不会命中 `XiaomiEcIo.sys`、`VirtualFileSystem2.sys` 或 `TM2424` 专属脚本条件。

这不等于安装器不会安装任何驱动或服务。仍有无条件动作，且完整负载未审计、未在台式机执行。

## 6. 目标笔记本结果

操作者反馈：

- 使用最终的 `VERSION.dll` 与 `xpm_core.dll` 后，笔记本通过机型校验并进入安装；
- 安装进度到 **99%** 长时间不动，同时一个线程持续满载；
- 继续等待一段时间后，安装完成。

因此 99% 阶段不能仅凭“单线程满载”判定为死锁，可能是耗时的解压或校验。具体代码位置未在目标笔记本上取样。若今后出现持续更久且不再推进的实例，可使用 `tools/collect_hang.ps1` 获取线程栈与 ETL 再定位。
