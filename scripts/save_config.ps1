param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir
)

function Clean-Value([string]$value) {
    if ($null -eq $value) { return '' }
    return $value.Trim()
}

$port = Clean-Value $env:CFG_PORT
if (-not $port) { $port = '5555' }
$ftpPort = Clean-Value $env:CFG_FTP_PORT
if (-not $ftpPort) { $ftpPort = '2121' }
$ftpUser = Clean-Value $env:CFG_FTP_USER
$password = Clean-Value $env:CFG_PASSWORD
$serial = Clean-Value $env:CFG_SERIAL
$model = Clean-Value $env:CFG_MODEL
$name = Clean-Value $env:CFG_NAME
$customPort = Clean-Value $env:CFG_CUSTOM_PORT
if (-not $customPort) { $customPort = '0' }
# 兜底：密码不允许为空，没传就自动生成 8 位
if ([string]::IsNullOrEmpty($password)) {
    $chars = 'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnpqrstuvwxyz23456789'
    $password = -join (1..8 | ForEach-Object { $chars[(Get-Random -Maximum $chars.Length)] })
}
$passwordMode = if ([string]::IsNullOrEmpty($password)) { 'none' } else { 'custom' }
$manageAll = Clean-Value $env:CFG_MANAGE_ALL
if (-not $manageAll) { $manageAll = '1' }
$manageList = Clean-Value $env:CFG_MANAGE_LIST
if ($manageAll -eq '1') { $manageList = '' }

$oldFtpUser = ''
$oldAllowScan = ''
$oldScanInterval = ''
$oldMount = ''
$oldRoot = ''

$configPath = Join-Path $BaseDir 'config.ini'
if (Test-Path -LiteralPath $configPath) {
    foreach ($line in Get-Content -LiteralPath $configPath -Encoding UTF8 -ErrorAction SilentlyContinue) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#')) { continue }
        $kv = $t -split '=', 2
        if ($kv.Count -ne 2) { continue }
        $k = $kv[0].Trim().ToUpper()
        $v = $kv[1].Trim()
        switch ($k) {
            'FTP_USER' { $oldFtpUser = $v }
            'ALLOW_LAN_SCAN' { $oldAllowScan = $v }
            'LAN_SCAN_INTERVAL' { $oldScanInterval = $v }
            'MOUNT' { $oldMount = $v }
            'ROOT' { $oldRoot = $v }
        }
    }
}

if (-not $ftpUser) { $ftpUser = if ($oldFtpUser) { $oldFtpUser } else { 'anytime' } }
$allowScan = if ($oldAllowScan) { $oldAllowScan } else { '0' }
$scanInterval = if ($oldScanInterval) { $oldScanInterval } else { '60' }
$mount = if ($oldMount) { $oldMount } else { 'P:' }
$root = if ($oldRoot) { $oldRoot } else { '/sdcard' }

$lines = @(
    '# ADB-FTP PE Anytime 配置文件 by土狗',
    '# 项目：ADB-FTP PE Anytime —— 安卓 10-17 通用 ADB / FTP / 手机盘互通',
    '# PORT = 设备网络 ADB 端口',
    '# FTP_PORT / FTP_USER / FTP_PASSWORD = 电脑端 FTP 登录配置（密码必填，至少 6 位）',
    '# MANAGE_ALL=1 管理全部设备；MANAGE_ALL=0 时仅管理 MANAGE_LIST 中分号分隔的硬件序列号',
    '# ALLOW_LAN_SCAN=1 时每 60 秒扫描局域网找设备；0 只连已记录的设备（更安全，默认 0）',
    ('PORT=' + $port),
    ('PORT_CUSTOM=' + $customPort),
    ('FTP_PORT=' + $ftpPort),
    ('FTP_USER=' + $ftpUser),
    ('FTP_PASSWORD=' + $password),
    ('PASSWORD_MODE=' + $passwordMode),
    ('DEVICE_SERIAL=' + $serial),
    ('DEVICE_MODEL=' + $model),
    ('DEVICE_NAME=' + $name),
    ('MOUNT=' + $mount),
    ('ROOT=' + $root),
    ('MANAGE_ALL=' + $manageAll),
    ('MANAGE_LIST=' + $manageList),
    ('ALLOW_LAN_SCAN=' + $allowScan),
    ('LAN_SCAN_INTERVAL=' + $scanInterval),
    'CONFIGURED=1'
)

[System.IO.File]::WriteAllLines($configPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
Write-Output $configPath
exit 0