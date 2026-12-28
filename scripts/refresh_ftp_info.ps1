param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir
)

# 刷新电脑端连接信息：取真实局域网 IPv4，跳过 VPN / 虚拟网卡，重写 data\ftp_info.txt
$ErrorActionPreference = 'SilentlyContinue'
$ProgressPreference = 'SilentlyContinue'

try {
    $base = (Resolve-Path -LiteralPath $BaseDir).Path
} catch {
    exit 1
}

$cfgPath = Join-Path $base 'config.ini'
$ftpPort = '2121'
$ftpUser = 'anytime'
$hasPassword = $false
if (Test-Path -LiteralPath $cfgPath) {
    foreach ($line in Get-Content -LiteralPath $cfgPath -Encoding UTF8) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#')) { continue }
        $kv = $t -split '=', 2
        if ($kv.Count -ne 2) { continue }
        switch ($kv[0].Trim().ToUpper()) {
            'FTP_PORT' { if ($kv[1].Trim()) { $ftpPort = $kv[1].Trim() } }
            'FTP_USER' { if ($kv[1].Trim()) { $ftpUser = $kv[1].Trim() } }
            'FTP_PASSWORD' { if ($kv[1].Trim()) { $hasPassword = $true } }
        }
    }
}

$virtualPattern = 'Loopback|vEthernet|VMware|VirtualBox|Hyper-V|WSL|TAP|TUN|Tailscale|ZeroTier|WireGuard|OpenVPN|VPN|Bluetooth|Npcap|Wintun|Radmin|Hamachi|Sangfor|EasyConnect'
$routes = @(Get-NetRoute -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue)
$ip = ''
$fallbackIp = ''

$ifaces = @(Get-NetIPInterface -AddressFamily IPv4 -ConnectionState Connected -ErrorAction SilentlyContinue |
    Where-Object { $_.InterfaceAlias -notmatch $virtualPattern } |
    Sort-Object InterfaceMetric)

foreach ($i in $ifaces) {
    $addrs = @(Get-NetIPAddress -AddressFamily IPv4 -InterfaceIndex $i.InterfaceIndex -ErrorAction SilentlyContinue |
        Where-Object { $_.IPAddress -notmatch '^(127\.|169\.254\.)' -and $_.IPAddress -ne '0.0.0.0' })
    if ($addrs.Count -eq 0) { continue }
    $hasGateway = $false
    foreach ($r in $routes) {
        if ($r.InterfaceIndex -eq $i.InterfaceIndex) { $hasGateway = $true; break }
    }
    if ($hasGateway) { $ip = $addrs[0].IPAddress; break }
    if (-not $fallbackIp) { $fallbackIp = $addrs[0].IPAddress }
}

if (-not $ip -and $fallbackIp) { $ip = $fallbackIp }

if (-not $ip) {
    try {
        $sock = New-Object System.Net.Sockets.Socket([System.Net.Sockets.AddressFamily]::InterNetwork, [System.Net.Sockets.SocketType]::Dgram, [System.Net.Sockets.ProtocolType]::Udp)
        $sock.Connect('223.5.5.5', 80)
        $ip = ([System.Net.IPEndPoint]$sock.LocalEndPoint).Address.ToString()
        $sock.Close()
    } catch { }
}

if (-not $ip) {
    Write-Output ''
    Write-Output '没有取到局域网 IP：电脑可能没连网络，暂时保留原来的连接信息喵~'
    Write-Output ''
    exit 1
}

$dataDir = Join-Path $base 'data'
if (-not (Test-Path -LiteralPath $dataDir)) { New-Item -ItemType Directory -Force -Path $dataDir | Out-Null }
$infoPath = Join-Path $dataDir 'ftp_info.txt'

$started = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
if (Test-Path -LiteralPath $infoPath) {
    foreach ($l in Get-Content -LiteralPath $infoPath -Encoding UTF8) {
        if ($l -match '^\s*STARTED\s*=') {
            $old = ($l -split '=', 2)[1].Trim()
            if ($old) { $started = $old }
        }
    }
}

$pwMode = if ($hasPassword) { 'custom' } else { 'none' }
$content = @(
    ('IP=' + $ip),
    ('FTP_PORT=' + $ftpPort),
    ('FTP_USER=' + $ftpUser),
    ('PASSWORD_MODE=' + $pwMode),
    ('STARTED=' + $started)
) -join "`r`n"

[System.IO.File]::WriteAllText($infoPath, $content + "`r`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Output ''
Write-Output ('已刷新电脑端连接信息：' + $ip + ':' + $ftpPort + '喵~')
Write-Output ''
exit 0