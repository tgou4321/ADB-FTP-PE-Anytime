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

function Get-LocalIPv4Fallback {
    foreach ($row in @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue)) {
        $ip = [string]$row.IPAddress
        if (-not $ip) { continue }
        if ($ip.StartsWith('127.') -or $ip.StartsWith('169.254.')) { continue }
        if ($row.InterfaceAlias -match '(?i)vEthernet|Loopback|WSL|Docker') { continue }
        return $ip
    }
    return ''
}

function Get-PcIdentity([string]$Root) {
    $dataDir = Join-Path $Root 'data'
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

$pc = Get-PcIdentity $BaseDir
$pcId = $pc.Id
if (-not ($pcId -match '^[A-Za-z0-9._-]{1,64}$')) { exit 0 }

$ftpMap = Read-IniMap (Join-Path $BaseDir 'data\ftp_info.txt')
$pcIp = ConvertTo-IniSafe ([string]$ftpMap['IP'])
if ($pcIp -and ($pcIp.StartsWith('127.') -or $pcIp.StartsWith('169.254.'))) { $pcIp = '' }
if ($pcIp) {
    $stillThere = Get-NetIPAddress -IPAddress $pcIp -ErrorAction SilentlyContinue
    if (-not $stillThere) { $pcIp = '' }
}
if (-not $pcIp) { $pcIp = Get-LocalIPv4Fallback }
if (-not $pcIp) { exit 0 }

$cfgMap = Read-IniMap (Join-Path $BaseDir 'config.ini')
$ftpPort = [string]$ftpMap['FTP_PORT']
if (-not $ftpPort) { $ftpPort = [string]$cfgMap['FTP_PORT'] }
if (-not $ftpPort) { $ftpPort = '2121' }
$ftpUser = [string]$ftpMap['FTP_USER']
if (-not $ftpUser) { $ftpUser = [string]$cfgMap['FTP_USER'] }
$ftpPass = [string]$cfgMap['FTP_PASSWORD']
$adbPort = [string]$cfgMap['PORT']
if (-not $adbPort) { $adbPort = '5555' }
$pcName = ConvertTo-IniSafe ([string]$pc.Name)

$pcInfoTmp = ''
try {
    $pcInfoTmp = Join-Path $env:TEMP ('adbfp_pc_' + $pcId + '.ini')
    $infoLines = @(
        ('PC_ID=' + $pcId),
        ('PC_NAME=' + $pcName),
        ('PC_IP=' + (ConvertTo-IniSafe $pcIp)),
        ('FTP_PORT=' + (ConvertTo-IniSafe $ftpPort)),
        ('FTP_USER=' + (ConvertTo-IniSafe $ftpUser)),
        ('FTP_PASSWORD=' + (ConvertTo-IniSafe $ftpPass)),
        ('ADB_PORT=' + (ConvertTo-IniSafe $adbPort)),
        ('UPDATED=' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
    )
    [System.IO.File]::WriteAllText($pcInfoTmp, (($infoLines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
} catch {
    $pcInfoTmp = ''
}

$epoch = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
$tmp = Join-Path $env:TEMP ('adbfp_seen_' + $pcId + '.seen')
$lines = @(
    ('PC_ID=' + $pcId),
    ('PC_IP=' + $pcIp),
    ('LAST_SEEN_EPOCH=' + $epoch),
    ('LAST_SEEN=' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
)
try {
    [System.IO.File]::WriteAllText($tmp, (($lines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
} catch { exit 0 }

try {
    $devRaw = & $AdbPath devices 2>$null
} catch {
    Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
    if ($pcInfoTmp) { Remove-Item -LiteralPath $pcInfoTmp -Force -ErrorAction SilentlyContinue }
    exit 0
}

$seen = @{}
foreach ($line in @($devRaw)) {
    if (-not $line) { continue }
    $parts = @($line.Trim() -split '\s+')
    if ($parts.Count -lt 2) { continue }
    if ($parts[1] -ne 'device') { continue }
    $serial = $parts[0]
    $hwKey = [string]((& $AdbPath -s $serial shell getprop ro.serialno 2>$null) | Select-Object -First 1)
    $hwKey = $hwKey.Trim()
    if (-not $hwKey -or $hwKey -match '^(?i)(unknown|null)$') { $hwKey = $serial }
    if ($seen.ContainsKey($hwKey)) { continue }
    $seen[$hwKey] = $true

    $remote = "/data/local/tmp/adbfp_seen_$pcId.seen"
    & $AdbPath -s $serial push $tmp $remote >$null 2>$null
    if ($LASTEXITCODE -ne 0) { continue }
    $suCmd = "su -c 'umask 077; mkdir -p /data/adb/adbfp_pe_anytime/pcs; chown root:root /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; chmod 700 /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; cp $remote /data/adb/adbfp_pe_anytime/pcs/$pcId.seen.tmp; chmod 600 /data/adb/adbfp_pe_anytime/pcs/$pcId.seen.tmp; mv -f /data/adb/adbfp_pe_anytime/pcs/$pcId.seen.tmp /data/adb/adbfp_pe_anytime/pcs/$pcId.seen; rm -f $remote'"
    & $AdbPath -s $serial shell $suCmd >$null 2>$null

    if ($pcInfoTmp -and (Test-Path -LiteralPath $pcInfoTmp)) {
        $check = @(& $AdbPath -s $serial shell "su -c 'test -s /data/adb/adbfp_pe_anytime/pcs/$pcId.ini && echo OK'" 2>$null)
        if (-not [bool]($check -match 'OK')) {
            $remoteInfo = "/data/local/tmp/adbfp_pc_$pcId.ini"
            & $AdbPath -s $serial push $pcInfoTmp $remoteInfo >$null 2>$null
            if ($LASTEXITCODE -eq 0) {
                $infoCmd = "su -c 'umask 077; mkdir -p /data/adb/adbfp_pe_anytime/pcs; chown root:root /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; chmod 700 /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; cp $remoteInfo /data/adb/adbfp_pe_anytime/pcs/$pcId.ini.tmp; chmod 600 /data/adb/adbfp_pe_anytime/pcs/$pcId.ini.tmp; mv -f /data/adb/adbfp_pe_anytime/pcs/$pcId.ini.tmp /data/adb/adbfp_pe_anytime/pcs/$pcId.ini; if [ ! -f /data/adb/adbfp_pe_anytime/selected_pc ]; then echo $pcId > /data/adb/adbfp_pe_anytime/selected_pc; chmod 600 /data/adb/adbfp_pe_anytime/selected_pc; fi; cp /data/adb/adbfp_pe_anytime/pcs/$pcId.ini /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; chmod 600 /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; rm -f $remoteInfo'"
                & $AdbPath -s $serial shell $infoCmd >$null 2>$null
            }
        }
    }
}

Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
if ($pcInfoTmp) { Remove-Item -LiteralPath $pcInfoTmp -Force -ErrorAction SilentlyContinue }
exit 0