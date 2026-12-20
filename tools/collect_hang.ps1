[CmdletBinding()]
param(
    [int]$ProcessId = 0,
    [string]$OutputDir = '',
    [string]$InstallDir = 'R:\Program Files\MI\XiaomiPCManager',
    [int]$SampleSeconds = 3,
    [int]$SinceMinutes = 180,
    [switch]$Dump,
    [switch]$Etl,
    [int]$EtlSeconds = 15,
    [string]$ProcDumpPath = ''
)

$ErrorActionPreference = 'Stop'

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Error 'Run this script from an elevated PowerShell window. The installer is elevated, so its modules, threads and dump cannot be read reliably from a normal token.'
    exit 2
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    $OutputDir = Join-Path $env:SystemDrive "Temp\xpm-hang-$stamp"
}
New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
$OutputDir = (Resolve-Path -LiteralPath $OutputDir).Path
$transcript = Join-Path $OutputDir 'transcript.txt'
Start-Transcript -Path $transcript -Force | Out-Null

function Write-Section([string]$Text) {
    Write-Host ''
    Write-Host ('=== ' + $Text + ' ===')
}

try {
    Write-Section 'System'
    $os = Get-CimInstance Win32_OperatingSystem
    $cs = Get-CimInstance Win32_ComputerSystem
    [pscustomobject]@{
        Timestamp = (Get-Date).ToString('o')
        ComputerName = $env:COMPUTERNAME
        User = "$env:USERDOMAIN\$env:USERNAME"
        Caption = $os.Caption
        Version = $os.Version
        BuildNumber = $os.BuildNumber
        LastBootUpTime = $os.LastBootUpTime
        Manufacturer = $cs.Manufacturer
        Model = $cs.Model
        TotalMemoryGB = [math]::Round($cs.TotalPhysicalMemory / 1GB, 2)
    } | Format-List | Tee-Object -FilePath (Join-Path $OutputDir 'system.txt')

    Write-Section 'Candidate processes'
    $all = @(Get-CimInstance Win32_Process)
    $namePattern = '^(XiaomiPCManager.*|MiSetup.*|distfile.*|7za?.*|XiaomiService.*|MiService.*|Install.*)\.exe$'
    $candidates = @($all | Where-Object { $_.Name -match $namePattern })
    $rows = foreach ($c in $candidates) {
        $p = Get-Process -Id $c.ProcessId -ErrorAction SilentlyContinue
        if ($null -ne $p) {
            [pscustomobject]@{
                ProcessId = $c.ProcessId
                ParentProcessId = $c.ParentProcessId
                Name = $c.Name
                ExecutablePath = $c.ExecutablePath
                CommandLine = $c.CommandLine
                CreationDate = $c.CreationDate
                TotalCpuSeconds = $p.CPU
                WorkingSetMB = [math]::Round($p.WorkingSet64 / 1MB, 1)
                ThreadCount = $p.Threads.Count
                Responding = $p.Responding
            }
        }
    }
    $rows | Sort-Object TotalCpuSeconds -Descending | Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'candidate-processes.txt') -Width 400
    $rows | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $OutputDir 'candidate-processes.json') -Encoding UTF8

    $target = $null
    if ($ProcessId -ne 0) {
        $target = $rows | Where-Object ProcessId -eq $ProcessId | Select-Object -First 1
        if ($null -eq $target) {
            $p = Get-Process -Id $ProcessId -ErrorAction Stop
            $target = [pscustomobject]@{ ProcessId = $p.Id; Name = $p.ProcessName; TotalCpuSeconds = $p.CPU }
        }
    } else {
        $target = $rows | Sort-Object TotalCpuSeconds -Descending | Select-Object -First 1
    }
    if ($null -eq $target) {
        throw 'No candidate installer process found. Re-run with -ProcessId <pid> from an elevated prompt while the installer is still at 99%.'
    }

    $targetId = [int]$target.ProcessId
    Write-Host ("Target process: {0} (PID {1})" -f $target.Name, $targetId)

    Write-Section 'Process tree'
    function Get-Descendants([int]$ParentId) {
        $children = @($all | Where-Object { $_.ParentProcessId -eq $ParentId })
        foreach ($child in $children) {
            $line = '{0} PID={1} Parent={2} Path={3} Cmd={4}' -f $child.Name, $child.ProcessId, $child.ParentProcessId, $child.ExecutablePath, $child.CommandLine
            Add-Content -LiteralPath (Join-Path $OutputDir 'process-tree.txt') -Value $line -Encoding UTF8
            Write-Host $line
            Get-Descendants -ParentId ([int]$child.ProcessId)
        }
    }
    Get-Descendants -ParentId $targetId

    Write-Section 'Thread CPU samples'
    function Get-ThreadSample([int]$Id) {
        $p = Get-Process -Id $Id -ErrorAction Stop
        $rows = foreach ($thread in $p.Threads) {
            $cpu = $null
            $startTime = $null
            $state = ''
            $waitReason = ''
            $priority = $null
            try { $cpu = $thread.TotalProcessorTime.TotalSeconds } catch { }
            try { $startTime = $thread.StartTime } catch { }
            try { $state = [string]$thread.ThreadState } catch { }
            try { $waitReason = [string]$thread.WaitReason } catch { }
            try { $priority = $thread.CurrentPriority } catch { }
            [pscustomobject]@{
                Id = $thread.Id
                CpuSeconds = $cpu
                ThreadState = $state
                WaitReason = $waitReason
                StartTime = $startTime
                Priority = $priority
            }
        }
        return @($rows)
    }

    $sampleStart = Get-Date
    $first = Get-ThreadSample -Id $targetId
    $processStartCpu = (Get-Process -Id $targetId).CPU
    Start-Sleep -Seconds $SampleSeconds
    $second = Get-ThreadSample -Id $targetId
    $sampleEnd = Get-Date
    $processEndCpu = (Get-Process -Id $targetId).CPU
    $elapsed = ($sampleEnd - $sampleStart).TotalSeconds
    if ($elapsed -le 0) { $elapsed = 1 }

    $firstById = @{}
    foreach ($t in $first) { $firstById[[int]$t.Id] = $t }
    $deltas = foreach ($t in $second) {
        $prior = $firstById[[int]$t.Id]
        $delta = $null
        if ($null -ne $prior -and $null -ne $prior.CpuSeconds -and $null -ne $t.CpuSeconds) {
            $delta = [double]$t.CpuSeconds - [double]$prior.CpuSeconds
        }
        [pscustomobject]@{
            ThreadId = $t.Id
            CpuDeltaSeconds = if ($null -eq $delta) { $null } else { [math]::Round($delta, 4) }
            ApproxCoresUsed = if ($null -eq $delta) { $null } else { [math]::Round($delta / $elapsed, 3) }
            TotalCpuSeconds = if ($null -eq $t.CpuSeconds) { $null } else { [math]::Round([double]$t.CpuSeconds, 4) }
            ThreadState = $t.ThreadState
            WaitReason = $t.WaitReason
            Priority = $t.Priority
            StartTime = $t.StartTime
        }
    }
    $deltas = @($deltas | Sort-Object CpuDeltaSeconds -Descending)
    $deltas | Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'thread-cpu.txt') -Width 300
    $deltas | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $OutputDir 'thread-cpu.json') -Encoding UTF8
    $deltas | Select-Object -First 12 | Format-Table -AutoSize | Out-Host
    $processDelta = [math]::Round(([double]$processEndCpu - [double]$processStartCpu) / $elapsed, 3)
    Write-Host ("Process total: about {0} cores used during {1:N2}s sample window" -f $processDelta, $elapsed)

    Write-Section 'Loaded modules'
    try {
        $modules = Get-Process -Id $targetId -Module -ErrorAction Stop | ForEach-Object {
            [pscustomobject]@{
                ModuleName = $_.ModuleName
                FileName = $_.FileName
                FileVersion = $_.FileVersionInfo.FileVersion
                ProductVersion = $_.FileVersionInfo.ProductVersion
                ModuleMemorySize = $_.ModuleMemorySize
            }
        }
        $modules | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $OutputDir 'modules.json') -Encoding UTF8
        $modules | Where-Object { $_.FileName -match 'VERSION|wtsapi|xpm_core|fastprox|wbem|Xiaomi|MiSetup' } | Format-Table -AutoSize | Out-Host
    } catch {
        Write-Warning ("Module enumeration failed: " + $_.Exception.Message)
    }

    Write-Section 'Network and services'
    Get-NetTCPConnection -OwningProcess $targetId -ErrorAction SilentlyContinue |
        Select-Object LocalAddress,LocalPort,RemoteAddress,RemotePort,State |
        Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'tcp-connections.txt') -Width 250
    Get-Service -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'Xiaomi|MiService|MiSmart|MAF|distfile|handoff|MiRemote|AIoT' } |
        Select-Object Status,Name,DisplayName | Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'services.txt') -Width 250

    Write-Section 'Installed version and target directory'
    $regPaths = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
    )
    Get-ItemProperty -Path $regPaths -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -match 'Xiaomi|小米|PCManager|电脑管家' } |
        Select-Object DisplayName,DisplayVersion,InstallLocation,UninstallString |
        Format-List | Out-File (Join-Path $OutputDir 'installed-software.txt') -Width 300
    foreach ($key in @(
        'HKLM:\SOFTWARE\Timi Personal Computing\Update\Clients\XiaomiPCManager',
        'HKLM:\SOFTWARE\MI\Update\XiaomiPCManager',
        'HKCU:\Software\MI\XiaomiPCManager'
    )) {
        if (Test-Path $key) {
            "REGISTRY $key" | Add-Content (Join-Path $OutputDir 'installed-software.txt')
            Get-ItemProperty $key | Format-List | Out-String -Width 300 | Add-Content (Join-Path $OutputDir 'installed-software.txt')
        }
    }
    if (Test-Path -LiteralPath $InstallDir) {
        Get-ChildItem -LiteralPath $InstallDir -Force -ErrorAction SilentlyContinue |
            Select-Object Mode,LastWriteTime,Length,FullName |
            Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'install-dir-top.txt') -Width 300
        Get-ChildItem -LiteralPath $InstallDir -Force -Directory -ErrorAction SilentlyContinue |
            Select-Object LastWriteTime,FullName |
            Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'install-dir-subdirs.txt') -Width 300
    } else {
        "InstallDir does not exist yet: $InstallDir" | Set-Content (Join-Path $OutputDir 'install-dir-top.txt')
    }

    Write-Section 'Recent logs'
    $since = (Get-Date).AddMinutes(-1 * $SinceMinutes)
    $logRoots = @(
        (Join-Path $env:ProgramData 'MI\AIoT\Log'),
        (Join-Path $env:ProgramData 'MI\XiaomiPcManager\Dump'),
        (Join-Path $env:ProgramData 'Timi Personal Computing'),
        (Join-Path $env:LOCALAPPDATA 'Temp')
    )
    $recent = @()
    foreach ($root in $logRoots) {
        if (Test-Path -LiteralPath $root) {
            $recent += @(Get-ChildItem -LiteralPath $root -Recurse -File -Force -ErrorAction SilentlyContinue |
                Where-Object { $_.LastWriteTime -ge $since -and $_.Length -le 30MB -and $_.Extension -match '^\.(log|txt|xml|json|dmp|mdmp|cab|etl)$' } |
                Select-Object -First 400)
        }
    }
    $recent = @($recent | Sort-Object LastWriteTime -Descending)
    $recent | Select-Object LastWriteTime,Length,FullName | Format-Table -AutoSize | Out-File (Join-Path $OutputDir 'recent-log-files.txt') -Width 400
    $logCopyDir = Join-Path $OutputDir 'logs'
    New-Item -ItemType Directory -Path $logCopyDir -Force | Out-Null
    $index = 0
    foreach ($file in ($recent | Select-Object -First 80)) {
        $index++
        $safeName = '{0:D3}_{1}' -f $index, ($file.Name -replace '[^A-Za-z0-9._-]', '_')
        try { Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $logCopyDir $safeName) -Force } catch { }
    }

    Write-Section 'Recent application events'
    $events = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = $since } -ErrorAction SilentlyContinue |
        Where-Object { $_.ProviderName -match 'Application Error|Windows Error Reporting|Application Hang|Service Control Manager|\.NET Runtime' } |
        Select-Object -First 100
    $events | Select-Object TimeCreated,ProviderName,Id,LevelDisplayName,Message |
        Format-List | Out-File (Join-Path $OutputDir 'application-events.txt') -Width 300

    if ($Etl) {
        Write-Section 'ETW CPU trace'
        $wpr = Get-Command wpr.exe -ErrorAction SilentlyContinue
        if ($null -eq $wpr) {
            Write-Warning 'wpr.exe not found; skip ETW capture.'
        } else {
            $etlPath = Join-Path $OutputDir 'cpu-spin.etl'
            & $wpr.Source -start CPU -filemode | Out-File (Join-Path $OutputDir 'wpr-start.txt') -Width 300
            Write-Host ("ETW recording for {0} seconds. Keep the installer in its current state." -f $EtlSeconds)
            Start-Sleep -Seconds $EtlSeconds
            & $wpr.Source -stop $etlPath | Out-File (Join-Path $OutputDir 'wpr-stop.txt') -Width 300
        }
    }

    if ($Dump) {
        Write-Section 'Full process dump'
        $dumpPath = Join-Path $OutputDir ("{0}_{1}_full.dmp" -f ($target.Name -replace '[^A-Za-z0-9._-]', '_'), $targetId)
        $candidatesForDump = @()
        if (-not [string]::IsNullOrWhiteSpace($ProcDumpPath)) { $candidatesForDump += $ProcDumpPath }
        $command = Get-Command procdump64.exe -ErrorAction SilentlyContinue
        if ($null -ne $command) { $candidatesForDump += $command.Source }
        $command = Get-Command procdump.exe -ErrorAction SilentlyContinue
        if ($null -ne $command) { $candidatesForDump += $command.Source }
        $candidatesForDump += @(
            'C:\SysinternalsSuite\procdump64.exe',
            'C:\Sysinternals\procdump64.exe',
            'C:\Tools\procdump64.exe',
            (Join-Path $PSScriptRoot 'procdump64.exe')
        )
        $procdump = $candidatesForDump | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
        if ($procdump) {
            Write-Host ("Capturing full dump with {0} ..." -f $procdump)
            & $procdump -accepteula -ma $targetId $dumpPath 2>&1 | Tee-Object -FilePath (Join-Path $OutputDir 'procdump.txt')
        } else {
            $hint = "Procdump not found. Download Sysinternals Process Dump and run: procdump64.exe -accepteula -ma $targetId `"$dumpPath`""
            Write-Warning $hint
            $hint | Set-Content (Join-Path $OutputDir 'DUMP_NEEDED.txt')
        }
    } else {
        Write-Host 'No dump requested. Re-run with -Dump (recommended) while the process is still stuck.'
    }

    Write-Section 'Finished'
    Write-Host ("Evidence directory: {0}" -f $OutputDir)
    Write-Host 'Do not close the installer until the dump transfer has completed.'
} catch {
    Write-Error ($_ | Out-String)
} finally {
    Stop-Transcript | Out-Null
}
