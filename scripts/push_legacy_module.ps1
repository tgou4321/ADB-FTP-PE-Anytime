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
$hasModule = Test-Path -LiteralPath $moduleZip
$hasApk = Test-Path -LiteralPath $apkFile
if (-not $hasModule -and -not $hasApk) { exit 0 }

$remoteDir = '/storage/emulated/0/ADB-FTP PE Anytime'
$remoteZip = $remoteDir + '/ADB-FTP PE Anytime_Magisk_by土狗.zip'
$remoteApk = $remoteDir + '/ADB-FTP PE Anytime_by土狗.apk'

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

    & $AdbPath -s $serial shell "mkdir -p '$remoteDir'" >$null 2>$null

    # APK 与 Magisk 模块都推到手机存储，Android 7.1 到 Android 17+ 一视同仁；只放置不自动安装，由用户按需选择
    if ($hasApk) {
        & $AdbPath -s $serial push $apkFile $remoteApk >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            Write-Output ("已把守护 APK 放到手机存储：{0}（{1}，Android {2}，SDK {3}）喵~" -f $remoteApk, $name, $rel, $sdk)
Write-Output ''
        } else {
            Write-Output ("守护 APK 放置失败：{0}（不影响当前挂载）喵~" -f $name)
Write-Output ''
        }
    }
    if ($hasModule) {
        & $AdbPath -s $serial push $moduleZip $remoteZip >$null 2>$null
        if ($LASTEXITCODE -eq 0) {
            Write-Output ("已把 Magisk 模块放到手机存储：{0}（{1}，Android {2}，SDK {3}）喵~" -f $remoteZip, $name, $rel, $sdk)
Write-Output ''
        } else {
            Write-Output ("Magisk 模块放置失败：{0}（不影响当前挂载）喵~" -f $name)
Write-Output ''
        }
    }
    if ($hasApk -and $hasModule) {
        Write-Output ("{0}：APK 和 Magisk 模块都已放到手机文件夹，按需自己选择安装或刷入，不装也不影响当前挂载喵~" -f $name)
Write-Output ''
    }
}

exit 0