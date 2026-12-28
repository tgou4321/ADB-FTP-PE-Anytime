param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir,
    [string]$AdbPath = ''
)

$ErrorActionPreference = 'SilentlyContinue'
$ProgressPreference = 'SilentlyContinue'

if (-not $AdbPath) {
    $AdbPath = Join-Path $BaseDir 'tools\platform-tools\adb.exe'
    if (-not (Test-Path -LiteralPath $AdbPath)) { $AdbPath = 'adb' }
}

$moduleZip = Join-Path $BaseDir 'tools\magisk\ADB-FTP PE Anytime_Magisk_by土狗.zip'
$apkFile = Join-Path $BaseDir 'tools\apk\ADB-FTP PE Anytime_by土狗.apk'
$webuiApk = Join-Path $BaseDir 'tools\webui\ADB-FTP WebUI_by土狗.apk'
$hasModule = Test-Path -LiteralPath $moduleZip
$hasApk = Test-Path -LiteralPath $apkFile
$hasWebui = Test-Path -LiteralPath $webuiApk
if (-not $hasModule -and -not $hasApk) { exit 0 }

$remoteDir = '/storage/emulated/0/ADB-FTP PE Anytime'
$remoteZip = $remoteDir + '/ADB-FTP PE Anytime_Magisk_by土狗.zip'
$remoteApk = $remoteDir + '/ADB-FTP PE Anytime_by土狗.apk'
$remoteWebui = $remoteDir + '/ADB-FTP WebUI_by土狗.apk'
# 连接信息先放 /data/local/tmp（路径无空格、不用转义引号），再由 su 写进持久目录，全程不进手机存储

function ConvertTo-ShQuoted([string]$v) {
    if ($null -eq $v) { $v = '' }
    return "'" + $v.Replace("'", "'\''") + "'"
}

function Read-IniMap([string]$Path) {
    $map = @{}
    if (-not (Test-Path -LiteralPath $Path)) { return $map }
    foreach ($ln in @(Get-Content -LiteralPath $Path -Encoding UTF8 -ErrorAction SilentlyContinue)) {
        if (-not $ln) { continue }
        $t = $ln.Trim()
        if (-not $t -or $t.StartsWith('#') -or $t.IndexOf('=') -lt 1) { continue }
        $p = $t.IndexOf('=')
        $map[$t.Substring(0, $p).Trim()] = $t.Substring($p + 1).Trim()
    }
    return $map
}

function ConvertTo-IniSafe([string]$v) {
    if ($null -eq $v) { return '' }
    return (($v -replace "[`r`n]", ' ').Trim())
}

function Get-PcIdentity([string]$BaseDir) {
    $dataDir = Join-Path $BaseDir 'data'
    if (-not (Test-Path -LiteralPath $dataDir)) {
        New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
    }
    $file = Join-Path $dataDir 'pc_id.ini'
    $machineGuid = ''
    try {
        $machineGuid = [string](Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Cryptography' -Name MachineGuid -ErrorAction Stop).MachineGuid
    } catch {}
    $hostName = ConvertTo-IniSafe ([Environment]::MachineName)
    $map = Read-IniMap $file
    $id = [string]$map['PC_ID']
    $savedMachine = [string]$map['MACHINE_GUID']
    $valid = ($id -match '^[A-Za-z0-9._-]{1,64}$')
    $machineChanged = ($machineGuid -and $savedMachine -and ($savedMachine -ne $machineGuid))
    if (-not $valid -or $machineChanged) {
        $slug = ($hostName -replace '[^A-Za-z0-9._-]', '-').Trim('-')
        if (-not $slug) { $slug = 'pc' }
        if ($slug.Length -gt 32) { $slug = $slug.Substring(0, 32) }
        $suffix = 'local'
        if ($machineGuid) {
            try {
                $sha = [System.Security.Cryptography.SHA256]::Create()
                $hash = ([System.BitConverter]::ToString($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($machineGuid)))).Replace('-', '').Substring(0, 8).ToLowerInvariant()
                $suffix = $hash
            } catch {}
        }
        $id = $slug + '-' + $suffix
        $lines = @(
            ('PC_ID=' + $id),
            ('PC_NAME=' + $hostName),
            ('MACHINE_GUID=' + $machineGuid),
            ('CREATED=' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
        )
        try {
            [System.IO.File]::WriteAllText($file, (($lines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
        } catch {}
    }
    return [pscustomobject]@{ Id = $id; Name = $hostName }
}

function Get-LocalIPv4Fallback {
    try {
        $sock = New-Object System.Net.Sockets.Socket([System.Net.Sockets.AddressFamily]::InterNetwork, [System.Net.Sockets.SocketType]::Dgram, [System.Net.Sockets.ProtocolType]::Udp)
        $sock.Connect('223.5.5.5', 53)
        $ip = ([System.Net.IPEndPoint]$sock.LocalEndPoint).Address.ToString()
        $sock.Close()
        return $ip
    } catch { return '' }
}

# 读之前先刷新一次，避免 ftp_info.txt 残留 127.0.0.1 或过期的网卡地址
$refreshScript = Join-Path $BaseDir 'scripts\refresh_ftp_info.ps1'
if (Test-Path -LiteralPath $refreshScript) {
    try { & powershell -NoProfile -ExecutionPolicy Bypass -File $refreshScript -BaseDir $BaseDir *> $null } catch { }
}
# 生成要同步给手机模块 WebUI 的连接信息（电脑 IP / FTP 地址 / 用户名 / 密码 / ADB 端口）
$cfgMap = Read-IniMap (Join-Path $BaseDir 'config.ini')
$ftpMap = Read-IniMap (Join-Path $BaseDir 'data\ftp_info.txt')
$pcIp = [string]$ftpMap['IP']
if (-not $pcIp) { $pcIp = Get-LocalIPv4Fallback }
$ftpPort = [string]$ftpMap['FTP_PORT']
if (-not $ftpPort) { $ftpPort = [string]$cfgMap['FTP_PORT'] }
if (-not $ftpPort) { $ftpPort = '2121' }
$ftpUser = [string]$ftpMap['FTP_USER']
if (-not $ftpUser) { $ftpUser = [string]$cfgMap['FTP_USER'] }
$ftpPass = [string]$cfgMap['FTP_PASSWORD']
$adbPort = [string]$cfgMap['PORT']
if (-not $adbPort) { $adbPort = '5555' }
$pcInfoTmp = ''
$pcSeenTmp = ''
$pc = Get-PcIdentity $BaseDir
$pcId = $pc.Id
$pcName = ConvertTo-IniSafe $pc.Name
$nowText = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
$nowEpoch = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
if ($pcIp) {
    $pcInfoTmp = Join-Path $env:TEMP ('adbfp_pc_' + $pcId + '.ini')
    $infoLines = @(
        ('PC_ID=' + $pcId),
        ('PC_NAME=' + $pcName),
        ('PC_IP=' + (ConvertTo-IniSafe $pcIp)),
        ('FTP_PORT=' + (ConvertTo-IniSafe $ftpPort)),
        ('FTP_USER=' + (ConvertTo-IniSafe $ftpUser)),
        ('FTP_PASSWORD=' + (ConvertTo-IniSafe $ftpPass)),
        ('ADB_PORT=' + (ConvertTo-IniSafe $adbPort)),
        ('UPDATED=' + $nowText)
    )
    $pcSeenTmp = Join-Path $env:TEMP ('adbfp_seen_' + $pcId + '.seen')
    $seenLines = @(
        ('PC_ID=' + $pcId),
        ('PC_IP=' + (ConvertTo-IniSafe $pcIp)),
        ('LAST_SEEN_EPOCH=' + $nowEpoch),
        ('LAST_SEEN=' + $nowText)
    )
    try {
        [System.IO.File]::WriteAllText($pcInfoTmp, (($infoLines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
        [System.IO.File]::WriteAllText($pcSeenTmp, (($seenLines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
    } catch {
        $pcInfoTmp = ''
        $pcSeenTmp = ''
    }
}

try {
    $devRaw = & $AdbPath devices 2>$null
} catch {
    exit 0
}

$seen = @{}
foreach ($line in @($devRaw)) {
    if (-not $line) { continue }
    $parts = @($line.Trim() -split '\s+')
    if ($parts.Count -lt 2) { continue }
    $serial = $parts[0]
    $state = $parts[1]
    if ($state -ne 'device') { continue }

    $sdkText = [string]((& $AdbPath -s $serial shell getprop ro.build.version.sdk 2>$null) | Select-Object -First 1)
    $sdk = 0
    if (-not [int]::TryParse($sdkText.Trim(), [ref]$sdk)) { continue }

    # 同一设备可能同时以 USB 和网络出现在 adb devices 中，按硬件序列号去重
    $hwKey = [string]((& $AdbPath -s $serial shell getprop ro.serialno 2>$null) | Select-Object -First 1)
    $hwKey = $hwKey.Trim()
    if (-not $hwKey -or $hwKey -match '^(?i)(unknown|null)$') { $hwKey = $serial }
    if ($seen.ContainsKey($hwKey)) { continue }
    $seen[$hwKey] = $true

    $rel = [string]((& $AdbPath -s $serial shell getprop ro.build.version.release 2>$null) | Select-Object -First 1)
    $rel = $rel.Trim()
    $name = [string]((& $AdbPath -s $serial shell 'settings get global device_name' 2>$null) | Select-Object -First 1)
    $name = $name.Trim()
    if (-not $name -or $name -match '^(?i)(null|unknown|undefined)$') {
        $name = [string]((& $AdbPath -s $serial shell getprop ro.product.marketname 2>$null) | Select-Object -First 1)
        $name = $name.Trim()
    }
    if (-not $name -or $name -match '^(?i)(null|unknown|undefined)$') {
        $name = [string]((& $AdbPath -s $serial shell getprop ro.product.model 2>$null) | Select-Object -First 1)
        $name = $name.Trim()
    }
    if (-not $name) { $name = $serial }

    # 检测手机里是否已经存在目标文件夹：已存在则先问要不要写入（回车=写入，空格=不写入）
    $dirCheck = ''
    foreach ($dline in @(& $AdbPath -s $serial shell "[ -d '$remoteDir' ] && echo YES" 2>$null)) {
        if ([string]$dline -match 'YES') { $dirCheck = 'YES' }
    }
    $writeToFolder = $true
    if ($dirCheck -eq 'YES') {
        $interactive = ($env:ADBFP_NONINTERACTIVE -ne '1')
        try {
            if ([Console]::IsInputRedirected -or -not [Environment]::UserInteractive) { $interactive = $false }
        } catch {
            $interactive = $false
        }
        if (-not $interactive) {
            Write-Output '检测到手机已存在文件夹；当前是后台/非交互启动，默认不覆盖，保留原有文件喵~'
            Write-Output ''
            $writeToFolder = $false
        } else {
            Write-Output ("检测到手机已存在文件夹：{0}（{1}）喵~" -f $remoteDir, $name)
            Write-Output '是否写入并覆盖里面的文件？（回车=写入，空格=不写入，10 秒不选=不写入）喵~'
            Write-Output ''
            $picked = ''
            $deadline = [DateTime]::UtcNow.AddSeconds(10)
            while (-not $picked -and [DateTime]::UtcNow -lt $deadline) {
                try {
                    if ([Console]::KeyAvailable) {
                        $key = [Console]::ReadKey($true)
                        if ($key.Key -eq [ConsoleKey]::Enter) { $picked = 'yes' }
                        elseif ($key.Key -eq [ConsoleKey]::Spacebar) { $picked = 'no' }
                    }
                } catch {
                    $picked = 'no'
                    break
                }
                if (-not $picked) { Start-Sleep -Milliseconds 100 }
            }
            if (-not $picked) {
                $picked = 'no'
                Write-Output '10 秒内没有选择，默认不写入手机文件夹，保留原有文件喵~'
                Write-Output ''
            }
            if ($picked -eq 'no') {
                $writeToFolder = $false
                if (-not ($deadline -and [DateTime]::UtcNow -ge $deadline)) {
                    Write-Output '已跳过写入手机文件夹，保留原有文件喵~'
                    Write-Output ''
                }
            } else {
                Write-Output '好的，将写入并覆盖手机文件夹里的同名文件喵~'
                Write-Output ''
            }
        }
    }
    if ($writeToFolder) {
        & $AdbPath -s $serial shell "mkdir -p '$remoteDir'" >$null 2>$null
    }

    # APK 与 Magisk 模块都推到手机存储，Android 7.1 到 Android 17+ 一视同仁；只放置不自动安装，由用户按需选择
    if ($writeToFolder -and $hasApk) {
        & $AdbPath -s $serial push $apkFile $remoteApk >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            Write-Output ("已把守护 APK 放到手机存储：{0}（{1}，Android {2}，SDK {3}）喵~" -f $remoteApk, $name, $rel, $sdk)
Write-Output ''
        } else {
            Write-Output ("守护 APK 放置失败：{0}（不影响当前挂载）喵~" -f $name)
Write-Output ''
        }
    }
    if ($writeToFolder -and $hasModule) {
        & $AdbPath -s $serial push $moduleZip $remoteZip >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            Write-Output ("已把 Magisk 模块放到手机存储：{0}（{1}，Android {2}，SDK {3}）喵~" -f $remoteZip, $name, $rel, $sdk)
Write-Output ''
        } else {
            Write-Output ("Magisk 模块放置失败：{0}（不影响当前挂载）喵~" -f $name)
Write-Output ''
        }
    }
    if ($writeToFolder -and $hasWebui) {
        & $AdbPath -s $serial push $webuiApk $remoteWebui >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            Write-Output ("已把 WebUI 宿主 APK 放到手机存储：{0}（Android 7.x 可装，用来打开模块 WebUI）喵~" -f $remoteWebui)
Write-Output ''
        } else {
            Write-Output ("WebUI 宿主 APK 放置失败：{0}（不影响当前挂载）喵~" -f $name)
Write-Output ''
        }
    }
    if ($pcInfoTmp -and $pcSeenTmp -and (Test-Path -LiteralPath $pcInfoTmp) -and (Test-Path -LiteralPath $pcSeenTmp)) {
        $remoteDataDir = '/data/adb/adbfp_pe_anytime'
        $remotePcsDir = "$remoteDataDir/pcs"
        $remoteInfo = "/data/local/tmp/adbfp_pc_$pcId.ini"
        $remoteSeen = "/data/local/tmp/adbfp_seen_$pcId.seen"
        & $AdbPath -s $serial push $pcInfoTmp $remoteInfo >$null 2>$null
        $pushInfoOk = ($LASTEXITCODE -eq 0)
        & $AdbPath -s $serial push $pcSeenTmp $remoteSeen >$null 2>$null
        $pushSeenOk = ($LASTEXITCODE -eq 0)
        if ($pushInfoOk -and $pushSeenOk) {
            # 每台电脑只写自己的档案；目录 700、文件 600，密码不经过命令行
            $suCmd = "su -c 'umask 077; mkdir -p $remotePcsDir; chown root:root $remoteDataDir $remotePcsDir; chmod 700 $remoteDataDir $remotePcsDir; cp $remoteInfo $remotePcsDir/$pcId.ini.tmp; chmod 600 $remotePcsDir/$pcId.ini.tmp; mv -f $remotePcsDir/$pcId.ini.tmp $remotePcsDir/$pcId.ini; cp $remoteSeen $remotePcsDir/$pcId.seen.tmp; chmod 600 $remotePcsDir/$pcId.seen.tmp; mv -f $remotePcsDir/$pcId.seen.tmp $remotePcsDir/$pcId.seen; if [ ! -f $remoteDataDir/selected_pc ]; then echo $pcId > $remoteDataDir/selected_pc; chmod 600 $remoteDataDir/selected_pc; fi; cp $remotePcsDir/$pcId.ini /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; chmod 600 /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; rm -f $remoteInfo $remoteSeen'"
            & $AdbPath -s $serial shell $suCmd >$null 2>$null
            $synced = ''
            $checkCmd = "su -c 'test -s $remotePcsDir/$pcId.ini && echo OK'"
            foreach ($sline in @(& $AdbPath -s $serial shell $checkCmd 2>$null)) {
                if ([string]$sline -match 'OK') { $synced = 'OK' }
            }
            if ($synced -eq 'OK') {
                Write-Output ("已把连接信息同步进模块 WebUI：{0} / 电脑 ftp://{1}:{2}（用户名 {3}，密码已同步）喵~" -f $pcName, $pcIp, $ftpPort, $ftpUser)
Write-Output ''
            } else {
                Write-Output ("连接信息已传到手机，但写入模块目录失败（需要 Magisk root；刷入模块并重启后再运行一次即可）喵~")
Write-Output ''
            }
        } else {
            & $AdbPath -s $serial shell "rm -f $remoteInfo $remoteSeen" >$null 2>$null
        }
    }
    if ($pcIp) {
        # 如果手机装了无 root 守护 APK（com.tugou.adbfp），用显式广播把连接信息同步进应用私有配置
        $apkInstalled = $false
        foreach ($pline in @(& $AdbPath -s $serial shell 'pm path com.tugou.adbfp' 2>$null)) {
            if ([string]$pline -match '^package:') { $apkInstalled = $true }
        }
        if ($apkInstalled) {
            # -f 0x20 = FLAG_INCLUDE_STOPPED_PACKAGES，刚安装还没打开过也能收到
            $amCmd = 'am broadcast -f 0x20 -n com.tugou.adbfp/.InfoReceiver -a com.tugou.adbfp.action.PC_INFO' +
                ' --es PC_IP ' + (ConvertTo-ShQuoted $pcIp) +
                ' --es FTP_PORT ' + (ConvertTo-ShQuoted $ftpPort) +
                ' --es FTP_USER ' + (ConvertTo-ShQuoted $ftpUser) +
                ' --es FTP_PASSWORD ' + (ConvertTo-ShQuoted $ftpPass) +
                ' --es UPDATED ' + (ConvertTo-ShQuoted (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
            $bOk = $false
            foreach ($bline in @(& $AdbPath -s $serial shell $amCmd 2>$null)) {
                if ([string]$bline -match 'Broadcast completed') { $bOk = $true }
            }
            if ($bOk) {
                Write-Output ("已把连接信息同步进无 root 守护 APK：电脑 ftp://{0}:{1}（用户名 {2}，密码已同步）喵~" -f $pcIp, $ftpPort, $ftpUser)
                Write-Output ''
            }
        }
    }
    if ($writeToFolder -and $hasApk -and $hasModule) {
        Write-Output ("{0}：APK 和 Magisk 模块都已放到手机文件夹，按需自己选择安装或刷入，不装也不影响当前挂载喵~" -f $name)
Write-Output ''
    }
}

if ($pcInfoTmp -and (Test-Path -LiteralPath $pcInfoTmp)) {
    Remove-Item -LiteralPath $pcInfoTmp -Force -ErrorAction SilentlyContinue
}
if ($pcSeenTmp -and (Test-Path -LiteralPath $pcSeenTmp)) {
    Remove-Item -LiteralPath $pcSeenTmp -Force -ErrorAction SilentlyContinue
}

exit 0