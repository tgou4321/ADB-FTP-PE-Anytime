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
# 连接信息先放 /data/local/tmp（路径无空格、不用转义引号），再由 su 复制进模块目录，全程不进手机存储
$remoteInfo = '/data/local/tmp/adbfp_pc_info.ini'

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

function Get-LocalIPv4Fallback {
    try {
        $sock = New-Object System.Net.Sockets.Socket([System.Net.Sockets.AddressFamily]::InterNetwork, [System.Net.Sockets.SocketType]::Dgram, [System.Net.Sockets.ProtocolType]::Udp)
        $sock.Connect('223.5.5.5', 53)
        $ip = ([System.Net.IPEndPoint]$sock.LocalEndPoint).Address.ToString()
        $sock.Close()
        return $ip
    } catch { return '' }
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
if ($pcIp) {
    $pcInfoTmp = Join-Path $env:TEMP 'adbfp_pc_info.ini'
    $infoLines = @(
        ('PC_IP=' + $pcIp),
        ('FTP_PORT=' + $ftpPort),
        ('FTP_USER=' + $ftpUser),
        ('FTP_PASSWORD=' + $ftpPass),
        ('ADB_PORT=' + $adbPort),
        ('UPDATED=' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
    )
    try {
        [System.IO.File]::WriteAllText($pcInfoTmp, (($infoLines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
    } catch { $pcInfoTmp = '' }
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
        Write-Output ("检测到手机已存在文件夹：{0}（{1}）喵~" -f $remoteDir, $name)
        Write-Output '是否写入并覆盖里面的文件？（回车=写入，空格=不写入）喵~'
        Write-Output ''
        $picked = ''
        while (-not $picked) {
            try {
                $key = [Console]::ReadKey($true)
            } catch {
                # 读不到按键（例如非交互运行）时按“不写入”处理，避免误覆盖
                $picked = 'no'
                break
            }
            if ($key.Key -eq [ConsoleKey]::Enter) { $picked = 'yes' }
            elseif ($key.Key -eq [ConsoleKey]::Spacebar) { $picked = 'no' }
        }
        if ($picked -eq 'no') {
            $writeToFolder = $false
            Write-Output '已跳过写入手机文件夹，保留原有文件喵~'
            Write-Output ''
        } else {
            Write-Output '好的，将写入并覆盖手机文件夹里的同名文件喵~'
            Write-Output ''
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
    if ($pcInfoTmp -and (Test-Path -LiteralPath $pcInfoTmp)) {
        & $AdbPath -s $serial push $pcInfoTmp $remoteInfo >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            # 复制进模块目录后立刻删掉临时文件（pc_info.ini 只有 root 能读；命令里不能带双引号，Windows PowerShell 5.1 会吞掉）
            $suCmd = "su -c 'cp /data/local/tmp/adbfp_pc_info.ini /data/adb/modules/adbfp_pe_anytime/pc_info.ini && chmod 600 /data/adb/modules/adbfp_pe_anytime/pc_info.ini && rm -f /data/local/tmp/adbfp_pc_info.ini'"
            & $AdbPath -s $serial shell $suCmd >$null 2>$null
            $synced = ''
            $checkCmd = "su -c 'test -f /data/adb/modules/adbfp_pe_anytime/pc_info.ini && echo OK'"
            foreach ($sline in @(& $AdbPath -s $serial shell $checkCmd 2>$null)) {
                if ([string]$sline -match 'OK') { $synced = 'OK' }
            }
            if ($synced -eq 'OK') {
                Write-Output ("已把连接信息同步进模块 WebUI：电脑 ftp://{0}:{1}（用户名 {2}，密码已同步，手机 IP 由模块自动读取）喵~" -f $pcIp, $ftpPort, $ftpUser)
Write-Output ''
            } else {
                Write-Output ("连接信息已传到手机，但写入模块目录失败（需要 Magisk root；刷入模块并重启后再运行一次即可）喵~")
Write-Output ''
            }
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

exit 0