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
    'K70Pro_FTP_Guard',
    'K70Pro_Mount_Guard'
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

if ($Start) {
    Start-ScheduledTask -TaskName $taskName -ErrorAction Stop
    Write-Host '守护任务已注册并启动喵~'
Write-Host ''
} else {
    Write-Host '守护任务已注册并启用喵~'
Write-Host ''
}
exit 0