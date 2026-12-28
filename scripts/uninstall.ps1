param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir,
    [switch]$SkipServiceStop,
    [switch]$SkipSelfDelete,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Say([string]$text) {
    Write-Output $text
    Write-Output ''
}

try {
    $base = (Resolve-Path -LiteralPath $BaseDir).Path.TrimEnd('\')
} catch {
    Say '找不到项目目录，无法卸载喵~'
    exit 1
}

function Test-WinFspInstalled {
    foreach ($key in @('HKLM:\SOFTWARE\WOW6432Node\WinFsp', 'HKLM:\SOFTWARE\WinFsp')) {
        try {
            if (Test-Path -LiteralPath $key) {
                $props = Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue
                $dir = $props.InstallDir
                if ($dir -and (Test-Path -LiteralPath (Join-Path $dir 'bin\winfsp-x64.dll'))) { return $true }
            }
        } catch { }
    }
    return $false
}

function Get-WinFspProductCode {
    $paths = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
    )
    foreach ($p in $paths) {
        try {
            $item = Get-ItemProperty -Path $p -ErrorAction SilentlyContinue |
                Where-Object {
                    $_.DisplayName -like 'WinFsp*' -and
                    $_.PSChildName -match '^\{[0-9A-Fa-f\-]+\}$'
                } | Select-Object -First 1
            if ($item) { return [string]$item.PSChildName }
        } catch { }
    }
    return ''
}

function Get-ProjectFirewallRuleNames {
    $names = New-Object System.Collections.Generic.List[string]
    try {
        $filters = @(Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue)
        foreach ($f in $filters) {
            $prog = [string]$f.Program
            if (-not $prog) { continue }
            $prog = $prog.Trim('"')
            if ($prog.StartsWith($base + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
                try {
                    $rule = $f | Get-NetFirewallRule -ErrorAction SilentlyContinue
                    if ($rule -and $rule.Name) {
                        $rn = [string]$rule.Name
                        if (-not $names.Contains($rn)) { $names.Add($rn) }
                    }
                } catch { }
            }
        }
    } catch { }
    return @($names)
}

$winFspFlag = Join-Path $base 'data\winfsp_installed_by_project.flag'
$winFspOwned = Test-Path -LiteralPath $winFspFlag
$winFspInstalled = Test-WinFspInstalled
$winFspCode = ''
if ($winFspOwned -and $winFspInstalled) { $winFspCode = Get-WinFspProductCode }
$firewallRules = @(Get-ProjectFirewallRuleNames)
$needWinFspRemoval = ($winFspOwned -and $winFspInstalled)

# 非管理员读不到防火墙规则，用 netsh 按名字再确认一次（只读，不需要提权）
$namedRule = 'ADB-FTP PE Anytime - Daemon (Private)'
$namedRulePresent = $false
try {
    $netshOut = @(& netsh advfirewall firewall show rule name="$namedRule" 2>$null)
    if ($netshOut) {
        $namedRulePresent = (@($netshOut | Where-Object { $_ -like "*$namedRule*" }).Count -gt 0)
    }
} catch { }

$needAdmin = $needWinFspRemoval -or ($firewallRules.Count -gt 0) -or $namedRulePresent

if ($DryRun) {
    Say '【预演】不会停止服务、不会卸载驱动，也不会删除任何项目文件喵~'
    Say '将停止守护程序、电脑端 FTP、手机盘挂载并移除本项目计划任务喵~'
    Say '将结束本项目启动的 adb 服务并清理临时目录中的 adbfp_* 文件喵~'
    if ($needWinFspRemoval) {
        if ($winFspCode) {
            Say ('将卸载本项目安装的 WinFsp 驱动：' + $winFspCode + ' 喵~')
        } else {
            Say '检测到 WinFsp 安装标记，但未读取到卸载代码，实际卸载会报错喵~'
        }
    } elseif ($winFspOwned) {
        Say '存在 WinFsp 安装标记，但系统里已经检测不到 WinFsp 驱动喵~'
    } elseif ($winFspInstalled) {
        Say '系统已有 WinFsp，但没有本项目安装标记，卸载时会保留喵~'
    } else {
        Say '未检测到 WinFsp 驱动，无需卸载喵~'
    }
    if ($firewallRules.Count -gt 0) {
        Say ('将移除本项目防火墙规则：' + ($firewallRules -join ', ') + ' 喵~')
    } else {
        Say '未发现本项目专用防火墙规则喵~'
    }
    Say ('项目文件夹、配置和工具都会完整保留在：' + $base + ' 喵~')
    Say '卸载后直接运行 0-一键使用.bat 即可重新安装驱动并恢复使用，无需重新配置喵~'
    exit 0
}

Set-Location -LiteralPath $env:TEMP

if (-not $SkipServiceStop) {
    Say '正在停止守护程序、电脑端 FTP、手机盘挂载和后台任务喵~'
    $stopScript = Join-Path $base 'scripts\stop_all.ps1'
    if (Test-Path -LiteralPath $stopScript) {
        try {
            $psExe = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
            Start-Process -FilePath $psExe -ArgumentList @(
                '-NoProfile', '-ExecutionPolicy', 'Bypass',
                '-File', ('"' + $stopScript + '"'),
                '-BaseDir', ('"' + $base + '"'),
                '-Unregister'
            ) -WindowStyle Hidden -Wait | Out-Null
        } catch { }
    }
    foreach ($tn in @('ADB-FTP PE Anytime - Daemon', 'ADB-FTP PE Anytime - Heartbeat', 'ADB-FTP PE Anytime - FTP', 'ADB-FTP PE Anytime - Mount', 'ADB-FTP_FTP_Guard', 'ADB-FTP_Mount_Guard')) {
        try {
            $task = Get-ScheduledTask -TaskName $tn -ErrorAction SilentlyContinue
            if ($task) {
                $mine = $false
                foreach ($act in @($task.Actions)) {
                    if ($act -and $act.Execute -and $act.Execute.StartsWith($base, [System.StringComparison]::OrdinalIgnoreCase)) {
                        $mine = $true
                    }
                }
                if ($tn -like 'ADB-FTP_*') { $mine = $true }
                if ($tn -eq 'ADB-FTP PE Anytime - Heartbeat') { $mine = $true }
                if ($mine) {
                    Stop-ScheduledTask -TaskName $tn -ErrorAction SilentlyContinue
                    Unregister-ScheduledTask -TaskName $tn -Confirm:$false -ErrorAction SilentlyContinue
                }
            }
        } catch { }
    }
    $adbExe = Join-Path $base 'tools\platform-tools\adb.exe'
    if (Test-Path -LiteralPath $adbExe) {
        try {
            $ap = Start-Process -FilePath $adbExe -ArgumentList 'kill-server' -WindowStyle Hidden -PassThru
            if (-not $ap.WaitForExit(3000)) { try { $ap.Kill() } catch { } }
        } catch { }
    }
    try {
        $procs = @(Get-CimInstance Win32_Process -ErrorAction SilentlyContinue)
        foreach ($p in $procs) {
            $cmd = [string]$p.CommandLine
            $exePath = [string]$p.ExecutablePath
            $name = ([string]$p.Name).ToLowerInvariant()
            $text = $cmd + ' ' + $exePath
            if ($name -eq 'adb.exe') {
                if ($exePath -and $exePath.StartsWith($base + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
                    try { Stop-Process -Id ([int]$p.ProcessId) -Force -ErrorAction SilentlyContinue } catch { }
                }
                continue
            }
            if ($text.IndexOf($base, [System.StringComparison]::OrdinalIgnoreCase) -lt 0) { continue }
            if ($name -in @('anytime_daemon.exe', 'anytime_ctl.exe', 'adbdrive.exe')) {
                try { Stop-Process -Id ([int]$p.ProcessId) -Force -ErrorAction SilentlyContinue } catch { }
            }
            if ($name -eq 'wscript.exe' -and ($cmd -match 'guard_daemon\.vbs|guard_task\.vbs')) {
                try { Stop-Process -Id ([int]$p.ProcessId) -Force -ErrorAction SilentlyContinue } catch { }
            }
        }
    } catch { }
    Start-Sleep -Milliseconds 1000
    Say '已停止全部服务并移除开机守护任务喵~'
} else {
    Say '已跳过服务停止步骤喵~'
}

$adminExit = 0
$driverRemoved = $false
if ($needAdmin) {
    if ($needWinFspRemoval) {
        Say '正在卸载本项目安装的 WinFsp 驱动（会弹出管理员确认框，请点“是”）喵~'
    } else {
        Say '正在清理本项目防火墙规则（会弹出管理员确认框，请点“是”）喵~'
    }
    $escBase = $base.Replace("'", "''")
    $escCode = $winFspCode.Replace("'", "''")
    $ruleLines = ''
    foreach ($rn in $firewallRules) {
        $ruleLines += "    '" + ([string]$rn).Replace("'", "''") + "',`r`n"
    }
    $elevToken = [guid]::NewGuid().ToString('N')
    $elevScript = Join-Path $env:TEMP ("adbfp_uninstall_elev_" + $elevToken + ".ps1")
    $elevText = @"
`$ErrorActionPreference = 'SilentlyContinue'
`$base = '$escBase'
`$productCode = '$escCode'
`$ruleNames = @(
$ruleLines)
foreach (`$rn in `$ruleNames) {
    if (`$rn) { Remove-NetFirewallRule -Name `$rn -ErrorAction SilentlyContinue | Out-Null }
Remove-NetFirewallRule -DisplayName 'ADB-FTP PE Anytime - Daemon (Private)' -ErrorAction SilentlyContinue | Out-Null
}
try {
    Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue | ForEach-Object {
        `$prog = [string]`$_.Program
        if (`$prog) {
            `$prog = `$prog.Trim('"')
            if (`$prog.StartsWith(`$base + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
                `$r = `$_ | Get-NetFirewallRule -ErrorAction SilentlyContinue
                if (`$r) { Remove-NetFirewallRule -Name `$r.Name -ErrorAction SilentlyContinue | Out-Null }
            }
        }
    }
} catch { }
`$rc = 0
if (`$productCode) {
    `$msiArgs = '/x "' + `$productCode + '" /qn /norestart'
    `$p = Start-Process -FilePath 'msiexec.exe' -ArgumentList `$msiArgs -Wait -PassThru
    `$rc = [int]`$p.ExitCode
    if (`$rc -eq 1605) { `$rc = 0 }
}
exit `$rc
"@
    $adminOk = $false
    $adminRc = -1
    try {
        [System.IO.File]::WriteAllText($elevScript, $elevText, (New-Object System.Text.UTF8Encoding($true)))
        $ep = Start-Process -FilePath 'powershell.exe' -ArgumentList @(
            '-NoProfile', '-ExecutionPolicy', 'Bypass',
            '-File', ('"' + $elevScript + '"')
        ) -Verb RunAs -Wait -PassThru
        $adminRc = [int]$ep.ExitCode
        if ($adminRc -eq 0 -or $adminRc -eq 3010) { $adminOk = $true }
    } catch {
        $adminOk = $false
    }
    try { Remove-Item -LiteralPath $elevScript -Force -ErrorAction SilentlyContinue } catch { }
    if (-not $adminOk) {
        if ($needWinFspRemoval) {
            Say 'WinFsp 驱动未能卸载（可能取消了管理员确认或卸载失败），项目文件和配置已保留，重新运行 8-一键卸载.bat 可重试喵~'
        } else {
            Say '防火墙规则未能清理（可能取消了管理员确认），项目文件和配置已保留，重新运行 8-一键卸载.bat 可重试喵~'
        }
        exit 1
    }
    if ($needWinFspRemoval) {
        Start-Sleep -Milliseconds 500
        if ((Test-WinFspInstalled) -and (Get-WinFspProductCode)) {
            Say 'WinFsp 卸载程序已执行，但系统里仍能检测到 WinFsp；请重启电脑后重新运行 8-一键卸载.bat 再试喵~'
            exit 1
        }
        $driverRemoved = $true
        if ($adminRc -eq 3010) {
            Say '已卸载本项目安装的 WinFsp 驱动（重启电脑后完全生效）喵~'
        } else {
            Say '已卸载本项目安装的 WinFsp 驱动，电脑环境已恢复到安装前状态喵~'
        }
    } else {
        Say '已清理本项目防火墙规则喵~'
    }
} else {
    if (-not $winFspOwned -and $winFspInstalled) {
        Say '系统已有 WinFsp，但没有本项目安装标记，已保留喵~'
    } elseif ($winFspOwned -and -not $winFspInstalled) {
        Say 'WinFsp 驱动已不存在，无需卸载喵~'
    } else {
        Say '未检测到本项目安装的 WinFsp 驱动，无需卸载喵~'
    }
}

if ($needWinFspRemoval -and $driverRemoved) {
    try { Remove-Item -LiteralPath $winFspFlag -Force -ErrorAction SilentlyContinue } catch { }
} elseif ($winFspOwned -and -not $winFspInstalled) {
    try { Remove-Item -LiteralPath $winFspFlag -Force -ErrorAction SilentlyContinue } catch { }
}

try {
    Get-ChildItem -LiteralPath $env:TEMP -Filter 'adbfp_*' -File -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
} catch { }

Say ('项目文件夹、配置和全部工具已完整保留在：' + $base + ' 喵~')
Say '以后直接运行 0-一键使用.bat 即可重新安装驱动并恢复使用，无需重新配置喵~'
Say '一键卸载已完成，电脑环境已恢复喵~'
exit 0
