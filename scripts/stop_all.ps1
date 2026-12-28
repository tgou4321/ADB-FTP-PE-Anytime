param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir,
    [switch]$Unregister
)

$base = (Resolve-Path -LiteralPath $BaseDir).Path
$taskNames = @(
    'ADB-FTP PE Anytime - Daemon',
    'ADB-FTP PE Anytime - Heartbeat',
    'ADB-FTP PE Anytime - FTP',
    'ADB-FTP PE Anytime - Mount',
    'ADB-FTP_FTP_Guard',
    'ADB-FTP_Mount_Guard'
)

foreach ($name in $taskNames) {
    try {
        $task = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
        if ($task) {
            if ($Unregister) {
                Unregister-ScheduledTask -TaskName $name -Confirm:$false -ErrorAction SilentlyContinue
            } else {
                Stop-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
                Disable-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue | Out-Null
            }
        }
    } catch {}
}

$daemon = Join-Path $base 'bin\anytime_daemon.exe'
$ctl = Join-Path $base 'bin\anytime_ctl.exe'
if (Test-Path -LiteralPath $ctl) {
    try {
        $p = Start-Process -FilePath $ctl -ArgumentList '--shutdown' -WindowStyle Hidden -PassThru
        if (-not $p.WaitForExit(2500)) {
            try { $p.Kill() } catch {}
        }
    } catch {}
} elseif (Test-Path -LiteralPath $daemon) {
    try { & $daemon --shutdown *> $null } catch {}
}
Start-Sleep -Milliseconds 900

$procs = @(Get-CimInstance Win32_Process -ErrorAction SilentlyContinue)
foreach ($p in $procs) {
    $cmd = [string]$p.CommandLine
    $exePath = [string]$p.ExecutablePath
    $name = ([string]$p.Name).ToLowerInvariant()
    $text = $cmd + ' ' + $exePath
    if ($text.IndexOf($base, [System.StringComparison]::OrdinalIgnoreCase) -lt 0) { continue }
    $shouldStop = $false
    if ($name -eq 'anytime_daemon.exe') { $shouldStop = $true }
    if ($name -eq 'adbdrive.exe') { $shouldStop = $true }
    if ($name -eq 'wscript.exe' -and ($cmd -match 'guard_daemon\.vbs|guard_task\.vbs')) { $shouldStop = $true }
    if ($name -like 'python*' -and $cmd -match 'pc_ftp_server\.py') { $shouldStop = $true }
    if ($name -like 'powershell*' -and $cmd -match 'mount_watch\.ps1|connect_phone\.ps1') { $shouldStop = $true }
    if ($shouldStop) {
        try { Stop-Process -Id ([int]$p.ProcessId) -Force -ErrorAction SilentlyContinue } catch {}
    }
}
Start-Sleep -Milliseconds 500
Write-Host 'ADB-FTP PE Anytime 服务已停止喵~'
Write-Host ''
exit 0