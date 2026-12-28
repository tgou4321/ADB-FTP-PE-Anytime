param(
    [switch]$StopRunning,
    [switch]$Package
)

$ErrorActionPreference = 'Stop'
$base = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $base '.build\out'
$binDir = Join-Path $base 'bin'

function Write-Step([string]$text) {
    Write-Host ""
    Write-Host "== $text ==" -ForegroundColor Cyan
}

function Find-ToolchainBin {
    $candidates = @()
    if ($env:ADBFP_W64DEVKIT) { $candidates += $env:ADBFP_W64DEVKIT }
    $candidates += (Join-Path $base '.toolchain\w64devkit\bin')
    $candidates += (Join-Path $base 'tools\w64devkit\bin')
    $candidates += (Join-Path $base 'tools\w64devkit\w64devkit\bin')
    foreach ($c in $candidates) {
        if ($c -and (Test-Path -LiteralPath (Join-Path $c 'g++.exe')) -and
            (Test-Path -LiteralPath (Join-Path $c 'windres.exe'))) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    throw "w64devkit not found. Put it in .toolchain\w64devkit\bin or set ADBFP_W64DEVKIT."
}

function Get-SHA256([string]$path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($path)
    try {
        return ([BitConverter]::ToString($sha.ComputeHash($stream))).Replace('-', '')
    } finally {
        $stream.Dispose()
        $sha.Dispose()
    }
}

function Invoke-Checked([string]$exe, [string[]]$arguments, [string]$workDir) {
    Push-Location -LiteralPath $workDir
    try {
        & $exe @arguments
        if ($LASTEXITCODE -ne 0) {
            throw "Command failed ($LASTEXITCODE): $exe"
        }
    } finally {
        Pop-Location
    }
}

if (-not (Test-Path -LiteralPath (Join-Path $base 'src\console\main.cpp'))) {
    throw "Project root not found: $base"
}

$toolchain = Find-ToolchainBin
$gpp = Join-Path $toolchain 'g++.exe'
$windres = Join-Path $toolchain 'windres.exe'
Write-Step "Toolchain: $toolchain"

# A running console locks bin\anytime_console.exe. Never kill it silently.
$running = @(Get-Process -Name 'anytime_console','anytime_daemon' -ErrorAction SilentlyContinue)
$serviceWasRunning = [bool](Get-Process -Name 'anytime_daemon' -ErrorAction SilentlyContinue)
$consoleWasRunning = [bool](Get-Process -Name 'anytime_console' -ErrorAction SilentlyContinue)
$restoreAfterBuild = $false
if ($running.Count -gt 0) {
    if (-not $StopRunning) {
        $names = ($running | Select-Object -ExpandProperty ProcessName -Unique) -join ', '
        Write-Host "Running: $names" -ForegroundColor Yellow
        $answer = Read-Host "Stop them and continue? (Y/N)"
        if ($answer -notmatch '^[Yy]') {
            throw "Build cancelled. Close the console and stop the service, then run again."
        }
        $StopRunning = $true
    }
    if ($StopRunning) {
        Write-Step "Stopping running components"
        $stopScript = Join-Path $base 'scripts\stop_all.ps1'
        if (Test-Path -LiteralPath $stopScript) {
            & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $stopScript -BaseDir $base | Out-Null
        }
        Start-Sleep -Milliseconds 1200
        Get-Process -Name 'anytime_console','anytime_daemon' -ErrorAction SilentlyContinue |
            Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 500
        $restoreAfterBuild = $serviceWasRunning
    }
}

if (Test-Path -LiteralPath $buildDir) {
    Remove-Item -LiteralPath $buildDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$consoleOut = Join-Path $buildDir 'anytime_console.exe'
$daemonOut = Join-Path $buildDir 'anytime_daemon.exe'
$resOut = Join-Path $buildDir 'app.res'

Write-Step "Compiling anytime_console.exe"
Invoke-Checked $windres @('app.rc','-O','coff','-o',$resOut) (Join-Path $base 'src\console')
Invoke-Checked $gpp @(
    '-std=c++17','-O2','-s','-mwindows','-static','-static-libgcc','-static-libstdc++',
    '-Wl,-e,mainCRTStartup','main.cpp',$resOut,'-o',$consoleOut,
    '-lws2_32','-lshell32','-ldwmapi','-lgdiplus','-lcomdlg32'
) (Join-Path $base 'src\console')

Write-Step "Compiling anytime_daemon.exe"
Invoke-Checked $gpp @(
    '-std=c++17','-O2','-s','-mwindows','-static','-static-libgcc','-static-libstdc++',
    '-Wl,-e,WinMainCRTStartup','main.cpp','common.cpp','ftp_server.cpp','mount_manager.cpp',
    '-o',$daemonOut,'-lws2_32','-lshell32'
) (Join-Path $base 'src\daemon')

foreach ($p in @($consoleOut,$daemonOut)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "Missing build output: $p" }
}

$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
Write-Step "Updating bin (backup suffix _旧版_$stamp)"
$pairs = @(
    @{ New = $consoleOut; Name = 'anytime_console.exe' },
    @{ New = $daemonOut;  Name = 'anytime_daemon.exe' }
)
foreach ($pair in $pairs) {
    $target = Join-Path $binDir $pair.Name
    if (Test-Path -LiteralPath $target) {
        $backup = Join-Path $binDir ([IO.Path]::GetFileNameWithoutExtension($pair.Name) + "_旧版_$stamp.exe")
        Copy-Item -LiteralPath $target -Destination $backup -Force
    }
    Copy-Item -LiteralPath $pair.New -Destination $target -Force
    $item = Get-Item -LiteralPath $target
    $hash = Get-SHA256 $target
    Write-Host ("{0}  {1} bytes  SHA256 {2}" -f $item.Name, $item.Length, $hash)
}

if ($Package) {
    Write-Step "Creating local runnable package"
    $pkgRoot = Join-Path $base '.build\package'
    $pkgName = "ADB-FTP PE Anytime_本地构建_$stamp"
    $stage = Join-Path $pkgRoot $pkgName
    if (Test-Path -LiteralPath $pkgRoot) { Remove-Item -LiteralPath $pkgRoot -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $stage | Out-Null

    foreach ($dir in @('bin','tools','scripts','网页控制台','docs')) {
        $src = Join-Path $base $dir
        if (Test-Path -LiteralPath $src) {
            Copy-Item -LiteralPath $src -Destination $stage -Recurse -Force
        }
    }
    $pkgBin = Join-Path $stage 'bin'
    if (Test-Path -LiteralPath $pkgBin) {
        Get-ChildItem -LiteralPath $pkgBin -File | Where-Object { $_.Name -like '*旧版*' } | Remove-Item -Force
    }
    $topFiles = @(
        '0-一键使用.bat','1-初始化配置.bat','2-启动电脑FTP.bat','3-停止电脑FTP.bat',
        '4-重启服务.bat','5-桌面控制台.bat','6-构建程序.bat','7-一键备份.bat',
        '8-一键卸载.bat','9-停止全部.bat','README.md','README_使用说明_by土狗.txt',
        'LICENSE','第三方组件与许可_by土狗.txt'
    )
    foreach ($f in $topFiles) {
        $src = Join-Path $base $f
        if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination $stage -Force }
    }
    $template = Join-Path $base 'config.template.ini'
    if (Test-Path -LiteralPath $template) {
        Copy-Item -LiteralPath $template -Destination (Join-Path $stage 'config.template.ini') -Force
    }

    $releaseDir = Join-Path $base '发布\本地构建'
    New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null
    $zip = Join-Path $releaseDir "$pkgName.zip"
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
    Remove-Item -LiteralPath $pkgRoot -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host "Package: $zip"
    Write-Host ("Package SHA256: {0}" -f (Get-SHA256 $zip))
}

if ($restoreAfterBuild) {
    Write-Step "Restarting service"
    & cmd.exe /c "`"$base\4-重启服务.bat`" --no-pause"
    if ($consoleWasRunning) {
        Start-Process -FilePath (Join-Path $binDir 'anytime_console.exe') -WorkingDirectory $base
    }
}

Write-Step "Done"
Write-Host "Binaries are in $binDir"