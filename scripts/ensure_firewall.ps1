param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir,
    [switch]$Quiet
)

# 只给“专用网络”放行本项目守护程序，不碰公用网络
$ErrorActionPreference = 'SilentlyContinue'
$base = (Resolve-Path -LiteralPath $BaseDir).Path
$exe = Join-Path $base 'bin\anytime_daemon.exe'
$ruleName = 'ADB-FTP PE Anytime - Daemon (Private)'

# netsh 在普通权限下也能读，Get-NetFirewallRule 在本机非管理员读不到规则
function Get-RuleCount {
    $out = @(& netsh advfirewall firewall show rule name="$ruleName" 2>$null)
    if (-not $out -or $out.Count -eq 0) { return 0 }
    return @($out | Where-Object { $_ -like "*$ruleName*" }).Count
}

$count = Get-RuleCount

if (-not (Test-Path -LiteralPath $exe)) {
    if (-not $Quiet) { Write-Output '未找到 bin\anytime_daemon.exe，跳过防火墙设置喵~'; Write-Output '' }
    exit 1
}

if ($count -eq 1) {
    if (-not $Quiet) { Write-Output '防火墙已放行（仅专用网络）喵~'; Write-Output '' }
    exit 0
}

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
$isAdmin = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    if (-not $Quiet) {
        Write-Output '正在配置防火墙放行（只对专用网络）喵~'
        Write-Output ''
    }
    $argLine = '-NoProfile -ExecutionPolicy Bypass -File "{0}" -BaseDir "{1}"' -f $PSCommandPath, $base
    if ($Quiet) { $argLine = $argLine + ' -Quiet' }
    try {
        $p = Start-Process -FilePath 'powershell.exe' -ArgumentList $argLine -Verb RunAs -Wait -PassThru
    } catch {
        if (-not $Quiet) { Write-Output '没有拿到管理员权限，已跳过防火墙放行喵~'; Write-Output '' }
        exit 1
    }
    $count = Get-RuleCount
    if ($count -ge 1) {
        if (-not $Quiet) { Write-Output '防火墙已放行（仅专用网络）喵~'; Write-Output '' }
        exit 0
    }
    if (-not $Quiet) { Write-Output '防火墙规则没有加上，请检查 Windows 防火墙策略喵~'; Write-Output '' }
    exit 1
}

# 管理员：先清掉同名旧规则，保证只有一条
$existing = @(Get-NetFirewallRule -DisplayName $ruleName -ErrorAction SilentlyContinue)
foreach ($r in $existing) {
    Remove-NetFirewallRule -Name $r.Name -ErrorAction SilentlyContinue | Out-Null
}

New-NetFirewallRule -DisplayName $ruleName -Direction Inbound -Action Allow -Program $exe -Profile Private -Description 'ADB-FTP PE Anytime 电脑端 FTP（仅专用网络）' -ErrorAction SilentlyContinue | Out-Null

if ((Get-RuleCount) -ge 1) {
    if (-not $Quiet) { Write-Output '已添加防火墙放行：仅专用网络，程序为本项目守护喵~'; Write-Output '' }
    exit 0
}
if (-not $Quiet) { Write-Output '防火墙规则添加失败，请手动检查 Windows 防火墙喵~'; Write-Output '' }
exit 1