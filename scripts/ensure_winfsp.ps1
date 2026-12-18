param(
    [Parameter(Mandatory = $true)][string]$BaseDir
)

$installed = $false
foreach ($key in @('HKLM:\SOFTWARE\WOW6432Node\WinFsp', 'HKLM:\SOFTWARE\WinFsp')) {
    if (Test-Path -LiteralPath $key) {
        $props = Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue
        $dir = $props.InstallDir
        if ($dir -and (Test-Path -LiteralPath (Join-Path $dir 'bin\winfsp-x64.dll'))) {
            $installed = $true
            break
        }
    }
}
if ($installed) {
    exit 0
}

$msi = Join-Path $BaseDir 'tools\winfsp.msi'
if (-not (Test-Path -LiteralPath $msi)) {
    Write-Host '未找到 tools\winfsp.msi，无法自动挂载手机盘喵~'
Write-Host ''
    exit 1
}

Write-Host '首次挂载手机盘需要安装 WinFsp 驱动，接下来会弹出管理员确认框，请点“是”喵~'
Write-Host ''
try {
    $args = '/i "' + $msi + '" /qn /norestart'
    $p = Start-Process -FilePath 'msiexec.exe' -ArgumentList $args -Verb RunAs -Wait -PassThru
    if ($p.ExitCode -ne 0 -and $p.ExitCode -ne 3010) {
        Write-Host (('WinFsp 安装失败，退出码：' + $p.ExitCode) + '喵~')
Write-Host ''
        exit 1
    }
    try {
        $stateDir = Join-Path $BaseDir 'data'
        if (-not (Test-Path -LiteralPath $stateDir)) { New-Item -ItemType Directory -Path $stateDir -Force | Out-Null }
        $flagPath = Join-Path $stateDir 'winfsp_installed_by_project.flag'
        [System.IO.File]::WriteAllText($flagPath, ("installed=" + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
    } catch { }
}
catch {
    Write-Host (('没有获得管理员权限，已跳过 WinFsp 安装：' + $_.Exception.Message) + '喵~')
Write-Host ''
    exit 1
}
exit 0