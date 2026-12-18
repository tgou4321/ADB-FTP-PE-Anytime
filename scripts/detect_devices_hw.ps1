param(
    [Parameter(Mandatory = $true)]
    [string]$AdbPath,
    [string]$OutFile = ''
)

# ADB-FTP PE Anytime by土狗 - 设备检测（只读，不改设备）
# 输出格式：adbSerial|hwSerial|friendlyName|state|conn

if (-not (Test-Path -LiteralPath $AdbPath)) { exit 2 }

try {
    $out = & $AdbPath devices -l 2>$null
} catch {
    exit 3
}

function Get-PropValue([string]$serial, [string]$prop) {
    try {
        $v = & $AdbPath -s $serial shell getprop $prop 2>$null | Select-Object -First 1
        return ([string]$v).Trim()
    } catch { return '' }
}

function Get-SettingsDeviceName([string]$serial) {
    try {
        $v = & $AdbPath -s $serial shell settings get global device_name 2>$null | Select-Object -First 1
        return ([string]$v).Trim()
    } catch { return '' }
}

function Test-Placeholder([string]$value) {
    if (-not $value) { return $true }
    return ($value -match '^(?i)(null|unknown|android|未知|未知型号)$')
}

$result = New-Object System.Collections.Generic.List[string]
$lines = @($out | Select-Object -Skip 1 | Where-Object { $_.Trim() -ne '' })
foreach ($line in $lines) {
    $parts = @($line.Trim() -split '\s+')
    if ($parts.Count -lt 2) { continue }
    $adbSerial = $parts[0]
    $state = $parts[1]
    $conn = if ($adbSerial -match ':') { '网络' } else { 'USB' }

    $hwSerial = ''
    $friendlyName = ''
    if ($state -eq 'device') {
        $hwSerial = Get-PropValue $adbSerial 'ro.serialno'
        if (Test-Placeholder $hwSerial) { $hwSerial = Get-PropValue $adbSerial 'ro.boot.serialno' }
        if (Test-Placeholder $hwSerial) { $hwSerial = '' }

        $candidates = @(
            (Get-SettingsDeviceName $adbSerial),
            (Get-PropValue $adbSerial 'ro.product.marketname'),
            (Get-PropValue $adbSerial 'ro.product.vendor.marketname'),
            (Get-PropValue $adbSerial 'ro.product.odm.marketname'),
            (Get-PropValue $adbSerial 'ro.product.model')
        )
        foreach ($c in $candidates) {
            $t = ([string]$c -replace '\s+', ' ').Trim()
            if (-not (Test-Placeholder $t)) { $friendlyName = $t; break }
        }
    }
    if (-not $hwSerial) { $hwSerial = $adbSerial }

    $adbSerial = $adbSerial -replace '[|\r\n]', '/'
    $hwSerial = $hwSerial -replace '[|\r\n]', '/'
    $friendlyName = $friendlyName -replace '[|\r\n]', '/'
    $result.Add($adbSerial + '|' + $hwSerial + '|' + $friendlyName + '|' + $state + '|' + $conn)
}

if ($OutFile) {
    [System.IO.File]::WriteAllLines($OutFile, $result, [System.Text.Encoding]::Default)
} else {
    foreach ($r in $result) { Write-Output $r }
}