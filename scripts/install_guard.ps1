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
    'ADB-FTP PE Anytime - Heartbeat',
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

# 多电脑心跳已内置在 anytime_daemon.exe 内部（约 5 分钟一次，隐藏子进程 adb push）。
# 这里只清理旧版注册的独立心跳任务，不再创建新的 PowerShell/wscript 计划任务。
$hbName = 'ADB-FTP PE Anytime - Heartbeat'
try {
    $oldHb = Get-ScheduledTask -TaskName $hbName -ErrorAction SilentlyContinue
    if ($oldHb) {
        Stop-ScheduledTask -TaskName $hbName -ErrorAction SilentlyContinue
        Unregister-ScheduledTask -TaskName $hbName -Confirm:$false -ErrorAction SilentlyContinue
    }
} catch {}

if ($Start) {
    Start-ScheduledTask -TaskName $taskName -ErrorAction Stop
    Write-Host '守护任务已注册并启动喵~'
Write-Host ''
} else {
    Write-Host '守护任务已注册并启用喵~'
Write-Host ''
}
exit 0