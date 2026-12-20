# 安装器进度停滞的现场采集与远程调试

> 后续结果：目标笔记本曾在 99% 长时间停留、一个线程持续满载，但继续等待后安装完成。因此先给足时间，不要仅凭“99% 加单线程满载”判定为死锁。下面的工具用于真正长时间不再推进、重复卡死或需要确认热点代码的情况。

## 先保留现场

不要先结束安装器，也不要重启笔记本。一个线程持续占满 CPU 时，进程内存里的线程栈、模块列表和最后执行的代码是最直接的证据。记下三点：

- 卡住多久了，99% 是否一直不变；
- 任务管理器里哪个进程、哪个线程在占用 CPU；
- 安装器是否还在读写临时目录，还是完全没有 I/O。

本机目录 `tools\collect_hang.ps1` 已准备好，用来在笔记本上一次性采集这些信息。

## 最省事的方案：笔记本上的 DSH 采集，回传离线分析

在笔记本上需要三样工具：

1. **管理员 PowerShell**：安装器是提升权限运行的，普通权限读不到它的模块、线程和 dump。
2. **Sysinternals Process Dump（`procdump64.exe`）**：抓全量内存 dump。官方下载：`https://download.sysinternals.com/files/Procdump.zip`。也可以把 `procdump64.exe` 放到 `C:\Tools\` 或脚本同目录。
3. **Windows 自带的 `wpr.exe`**：抓 CPU 采样 ETW，定位自旋线程所在模块。Windows 11 一般自带。

把本目录的 [collect_hang.ps1](collect_hang.ps1) 复制到笔记本，例如 `C:\Temp\collect_hang.ps1`。在笔记本上打开管理员 PowerShell，执行：

```powershell
Set-ExecutionPolicy -Scope Process Bypass -Force
powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\Temp\collect_hang.ps1 -Dump -Etl -EtlSeconds 15
```

脚本默认自动选择 CPU 用量最高的安装器候选进程。若选错进程，指定 PID：

```powershell
.\collect_hang.ps1 -ProcessId 12345 -Dump -Etl -ProcDumpPath C:\Tools\procdump64.exe
```

默认结果在 `C:\Temp\xpm-hang-日期时间\`。关键文件：

| 文件 | 用途 |
| --- | --- |
| `thread-cpu.txt` / `.json` | 采样前后各线程 CPU 差，直接看出哪个线程在满负荷以及线程 TID |
| `*_full.dmp` | 安装器全量内存 dump，含所有线程栈与已加载模块 |
| `cpu-spin.etl` | 约 15 秒的 CPU 采样，可在 WPA/PerfView 看热点调用栈 |
| `modules.json` | 该进程实际加载的 DLL；用来确认 `VERSION.dll`、`xpm_core.dll` 是否进入了这个进程 |
| `candidate-processes.*`、`process-tree.txt` | 安装器及子进程、命令行、CPU |
| `logs\` | 最近三小时内相关目录里的安装日志、崩溃报告 |
| `application-events.txt`、`services.txt`、`install-dir-top.txt` | 系统事件、服务、目标目录快照 |

`R:` 上的安装目录默认是 `R:\Program Files\MI\XiaomiPCManager`；不同可加 `-InstallDir 'D:\实际路径'`。

全量 dump 可能达到数百 MB 到数 GB，先确认系统盘剩余空间。抓取时安装器会短暂冻结，完成后再回传整个证据目录。优先回传 `*_full.dmp`、`thread-cpu.txt`、`cpu-spin.etl`、`modules.json` 和 `logs`。若现场已经丢失，就重新复现到 99% 再运行；也可以先打开 Procmon 再复现。

## 可选：Procmon 看最后卡在哪里

Sysinternals Process Monitor 记录文件、注册表、进程、线程操作。卡住时启动并录 15–30 秒即可看到仍在重复的操作；若能先开 Procmon 再复现，则能看到完整最后一步。

```powershell
C:\Tools\Procmon64.exe /AcceptEula /Quiet /Minimized /BackingFile C:\Temp\xpm-hang\procmon.pml
# 保持安装器卡住，等待 15 到 30 秒
C:\Tools\Procmon64.exe /Terminate
```

用 Procmon 打开 `.pml`，过滤 `Process Name is XiaomiPCManager_dev_6.0.0.39.exe`（或对应子进程），按时间看最后几百条。可另存为 CSV 一起回传，不要把整个无过滤 PML 当成唯一证据。Procmon 自身也会抓大量事件，录制时间不要太长。

## 回传后如何分析

在当前台式机上已有 `C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe`，可直接分析 dump，例如：

```powershell
cdb.exe -z .\XiaomiPCManager_dev_6.0.0.39_12345_full.dmp `
  -logo .\dump-analysis.txt `
  -c ".symfix; .reload; !analyze -hang -v; !runaway; ~*k; q"
```

交互式 WinDbg/cdb 里重点看：

```text
!analyze -hang -v      自动归纳挂起原因
!runaway               每个线程消耗的 CPU 时间
~*k                    所有线程的调用栈
~<线程号>s             切到持续占 CPU 的线程
k / kp                 该线程的栈，观察最后停在哪个模块或循环
r                      寄存器和 RIP
lm a @rip              当前指令属于哪个模块
!locks / !cs -l        锁与临界区等待，适用于多线程互等
```

安装器是原生 x64 C++，公开符号可能没有，但模块名和偏移通常足够。IDA 数据库属于本地分析产物，不纳入仓库；自行用原安装器生成 `.i64` 后，可按 [README](../README.md) 列出的 RVA 对回静态函数。如果热点落在 `VERSION.dll`、`xpm_core.dll`、解压库或某个存储/文件系统驱动里，处理方向会完全不同。

`cpu-spin.etl` 可在 Windows Performance Analyzer 或 PerfView 中打开，看 CPU Usage (Sampled) 的调用树。ETL 与全量 dump 结合能区分“正常的大文件解压/哈希循环”和“死锁后的自旋”。

## 实时远程调试

这个场景不需要一上来就做内核调试。按侵入程度从低到高：

1. **DSH 在笔记本本地采集**：最推荐。远程操作的目的只是拿到 dump、ETL 和日志，离线分析更稳，不需要一直保持连接。
2. **Tailscale/ZeroTier + OpenSSH Server**：如果要我从当前机器直接操作笔记本，在两边装 Tailscale（或 ZeroTier），笔记本启用 Windows OpenSSH Server。只允许 Tailscale 网卡访问 SSH。之后我在当前机器用 `ssh` 跑只读采集命令；密码或一次性验证码不要发到对话里，使用密钥或由你在终端输入。
3. **WinDbg/cdb 远程调试服务**：需要在笔记本上有 `cdb.exe`。把当前机器的 `C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\` 整个目录复制过去即可。管理员终端在笔记本上执行：

   ```powershell
   cdb.exe -server tcp:port=5005 -p <卡住的PID>
   ```

   在当前台式机上连接：

   ```powershell
   cdb.exe -remote tcp:Port=5005,Server=<笔记本的Tailscale地址或主机名>
   ```

   只允许防火墙的 Tailscale/专用网络访问 5005，用完立即两边退出。`-server` 是调试服务，不是强认证服务，绝不要把端口映射到公网。
4. **内核调试**：只有当用户态 dump/ETL 指向存储过滤驱动、文件系统或内核锁时才需要。它要修改启动调试配置并重启笔记本，先不做。

远程桌面（RDP、RustDesk、AnyDesk）只能让你看界面，对自旋线程帮助有限；真正需要的是 dump、线程栈和 ETW。

## 与当前 DLL 的关系

最终 `VERSION.dll` 只在加载它的安装器进程里伪造 WMI。若 99% 时的线程栈落在 `VERSION.dll` 或 `xpm_core.dll`，就继续查代理；若落在解压、哈希、文件系统或另一个子进程里，则与机型校验通过后的安装阶段有关。`modules.json` 会先告诉我们这两个 DLL 是否在该卡住进程里，线程栈再决定下一步。
