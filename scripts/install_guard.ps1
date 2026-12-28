param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir,
    [switch]$Start
)

$ErrorActionPreference = 'Stop'
$base = (Resolve-Path -LiteralPath $BaseDir).Path
$exe = Join-Path $base 'bin\anytime_daemon.exe'
$ctl = Join-Path $base 'bin\anytime_ctl.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    Write-Host (('缺少守护程序：' + $exe) + '喵~')
Write-Host ''
    exit 1
}
if (-not (Test-Path -LiteralPath $ctl)) {
    Write-Host (('缺少控制程序：' + $ctl) + '喵~')
Write-Host ''
    exit 1
}

$legacyNames = @(
    'ADB-FTP PE Anytime - FTP',
    'ADB-FTP PE Anytime - Mount',
    'ADB-FTP_FTP_Guard',
    'ADB-FTP_Mount_Guard'
)
foreach ($name in $legacyNames) {
    try {
        $task = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
        if ($task) {
            Stop-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
            Unregister-ScheduledTask -TaskName $name -Confirm:$false -ErrorAction SilentlyContinue
        }
    } catch {}
}

$taskName = 'ADB-FTP PE Anytime - Daemon'
try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch {}

$userId = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
$action = New-ScheduledTaskAction -Execute $exe -Argument '--background'
$triggerLogon = New-ScheduledTaskTrigger -AtLogOn -User $userId
$triggerRepeat = New-ScheduledTaskTrigger -Once -At ((Get-Date).AddSeconds(10)) -RepetitionInterval (New-TimeSpan -Minutes 1) -RepetitionDuration (New-TimeSpan -Days 3650)
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -MultipleInstances IgnoreNew -ExecutionTimeLimit ([TimeSpan]::Zero)
$principal = New-ScheduledTaskPrincipal -UserId $userId -LogonType Interactive -RunLevel Limited
Register-ScheduledTask -TaskName $taskName -Action $action -Trigger @($triggerLogon, $triggerRepeat) -Settings $settings -Principal $principal -Description 'ADB-FTP PE Anytime 单进程守护 by土狗' -Force | Out-Null
try { Enable-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue | Out-Null } catch {}

# 多电脑心跳：每 5 分钟只更新当前电脑的 .seen，不改档案里的密码/端口
$hbName = 'ADB-FTP PE Anytime - Heartbeat'
$hbScript = Join-Path $base 'scripts\pc_heartbeat.ps1'
if (Test-Path -LiteralPath $hbScript) {
    try { Stop-ScheduledTask -TaskName $hbName -ErrorAction SilentlyContinue } catch {}
    $psExe = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $hbArgs = '-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File "{0}" -BaseDir "{1}"' -f $hbScript, $base
    $hbAction = New-ScheduledTaskAction -Execute $psExe -Argument $hbArgs
    $hbTriggerLogon = New-ScheduledTaskTrigger -AtLogOn -User $userId
    $hbTriggerRepeat = New-ScheduledTaskTrigger -Once -At ((Get-Date).AddSeconds(20)) -RepetitionInterval (New-TimeSpan -Minutes 5) -RepetitionDuration (New-TimeSpan -Days 3650)
    $hbSettings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -MultipleInstances IgnoreNew -ExecutionTimeLimit ([TimeSpan]::Zero)
    try {
        Register-ScheduledTask -TaskName $hbName -Action $hbAction -Trigger @($hbTriggerLogon, $hbTriggerRepeat) -Settings $hbSettings -Principal $principal -Description 'ADB-FTP PE Anytime 多电脑心跳 by土狗' -Force | Out-Null
        Enable-ScheduledTask -TaskName $hbName -ErrorAction SilentlyContinue | Out-Null
    } catch {}
}

if ($Start) {
    Start-ScheduledTask -TaskName $taskName -ErrorAction Stop
    Write-Host '守护任务已注册并启动喵~'
Write-Host ''
} else {
    Write-Host '守护任务已注册并启用喵~'
Write-Host ''
}
exit 0