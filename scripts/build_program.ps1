param(
    [switch]$StopRunning,
    [switch]$Package,
    [switch]$CompileOnly,
    [switch]$Release
)

$ErrorActionPreference = 'Stop'
if ($Release -and $CompileOnly) {
    throw "-Release 和 -CompileOnly 不能同时使用；-Release 会自动编译到 .build\out，不改 bin、不停正在运行的服务。"
}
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

function Write-AsciiFile([string]$path, [string]$text) {
    [IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding($false)))
}

if (-not (Test-Path -LiteralPath (Join-Path $base 'src\console\main.cpp'))) {
    throw "Project root not found: $base"
}

$versionFile = Join-Path $base 'VERSION'
if (-not (Test-Path -LiteralPath $versionFile)) {
    throw "VERSION file not found: $versionFile"
}
$version = (Get-Content -LiteralPath $versionFile -Raw).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') {
    throw "VERSION must be in x.y.z format: $version"
}
$verParts = $version.Split('.')
$ver4Comma = '{0},{1},{2},0' -f $verParts[0], $verParts[1], $verParts[2]
$ver4Dotted = "$version.0"

$toolchain = Find-ToolchainBin
$env:PATH = "$toolchain;$env:PATH"
$gpp = Join-Path $toolchain 'g++.exe'
$windres = Join-Path $toolchain 'windres.exe'
Write-Step "Toolchain: $toolchain"
Write-Host "Version: $version"

# 先编译到 .build\out；CompileOnly 不碰运行中的进程和 bin，用于先验证编译
$serviceWasRunning = [bool](Get-Process -Name 'anytime_daemon' -ErrorAction SilentlyContinue)
$consoleWasRunning = [bool](Get-Process -Name 'anytime_console' -ErrorAction SilentlyContinue)
$restoreAfterBuild = $false
$restoreConsole = $false

if (-not $CompileOnly -and -not $Release) {
    # A running console locks bin\anytime_console.exe. Never kill it silently.
    $running = @(Get-Process -Name 'anytime_console','anytime_daemon' -ErrorAction SilentlyContinue)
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
            $restoreConsole = $consoleWasRunning
        }
    }
}

if (Test-Path -LiteralPath $buildDir) {
    Remove-Item -LiteralPath $buildDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

# 统一版本头（三个 exe 编译时都从 -I$buildDir 引用这一份）
Write-AsciiFile (Join-Path $buildDir 'generated_version.h') @"
#pragma once
#define ADBFP_VERSION "$version"
#define ADBFP_VERSION_WIDE L"$version"
"@

function New-VersionRc {
    param([string]$Path, [string]$InternalName, [string]$Description)
    $rc = @"
1 VERSIONINFO
FILEVERSION $ver4Comma
PRODUCTVERSION $ver4Comma
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "TuGou"
      VALUE "FileDescription", "ADB-FTP PE Anytime - $Description"
      VALUE "FileVersion", "$ver4Dotted"
      VALUE "InternalName", "$InternalName"
      VALUE "OriginalFilename", "$InternalName"
      VALUE "ProductName", "ADB-FTP PE Anytime"
      VALUE "ProductVersion", "$version"
      VALUE "Comments", "by TuGou"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
"@
    Write-AsciiFile $Path $rc
}

$consoleOut = Join-Path $buildDir 'anytime_console.exe'
$daemonOut = Join-Path $buildDir 'anytime_daemon.exe'
$ctlOut = Join-Path $buildDir 'anytime_ctl.exe'
$consoleRes = Join-Path $buildDir 'app.res'
$versionConsoleRc = Join-Path $buildDir 'version_console.rc'
$versionDaemonRc = Join-Path $buildDir 'version_daemon.rc'
$versionCtlRc = Join-Path $buildDir 'version_ctl.rc'
$versionConsoleRes = Join-Path $buildDir 'version_console.res'
$versionDaemonRes = Join-Path $buildDir 'version_daemon.res'
$versionCtlRes = Join-Path $buildDir 'version_ctl.res'
New-VersionRc $versionConsoleRc 'anytime_console.exe' 'Console'
New-VersionRc $versionDaemonRc 'anytime_daemon.exe' 'Daemon'
New-VersionRc $versionCtlRc 'anytime_ctl.exe' 'Control CLI'

Write-Step "Compiling resources (icon + unified version info)"
Invoke-Checked $windres @('app.rc','-O','coff','-o',$consoleRes) (Join-Path $base 'src\console')
# windres 内部调用预处理器时不会给绝对路径加引号；版本 rc 用相对文件名 + 输出目录作为工作目录
Invoke-Checked $windres @('version_console.rc','-O','coff','-o','version_console.res') $buildDir
Invoke-Checked $windres @('version_daemon.rc','-O','coff','-o','version_daemon.res') $buildDir
Invoke-Checked $windres @('version_ctl.rc','-O','coff','-o','version_ctl.res') $buildDir

Write-Step "Compiling anytime_console.exe"
Invoke-Checked $gpp @(
    '-std=c++17','-O2','-s','-mwindows','-static','-static-libgcc','-static-libstdc++',
    '-Wl,-e,mainCRTStartup',"-I$buildDir",
    'main.cpp','diagnostics.cpp',$consoleRes,$versionConsoleRes,'-o',$consoleOut,
    '-lws2_32','-lshell32','-ldwmapi','-lgdiplus','-lcomdlg32',
    '-ladvapi32','-liphlpapi','-lole32','-loleaut32'
) (Join-Path $base 'src\console')

Write-Step "Compiling anytime_daemon.exe"
Invoke-Checked $gpp @(
    '-std=c++17','-O2','-s','-mwindows','-static','-static-libgcc','-static-libstdc++',
    '-Wl,-e,WinMainCRTStartup',"-I$buildDir",
    'main.cpp','common.cpp','ftp_server.cpp','mount_manager.cpp','heartbeat.cpp',$versionDaemonRes,
    '-o',$daemonOut,'-lws2_32','-lshell32','-ladvapi32','-liphlpapi'
) (Join-Path $base 'src\daemon')

Write-Step "Compiling anytime_ctl.exe"
Invoke-Checked $gpp @(
    '-std=c++17','-O2','-s','-static','-static-libgcc','-static-libstdc++',
    "-I$buildDir",'anytime_ctl.cpp',$versionCtlRes,'-o',$ctlOut,'-lws2_32'
) (Join-Path $base 'src\daemon')

$outputs = @(
    @{ Path = $consoleOut; Name = 'anytime_console.exe' },
    @{ Path = $daemonOut;  Name = 'anytime_daemon.exe' },
    @{ Path = $ctlOut;     Name = 'anytime_ctl.exe' }
)
foreach ($o in $outputs) {
    if (-not (Test-Path -LiteralPath $o.Path)) { throw "Missing build output: $($o.Path)" }
    $item = Get-Item -LiteralPath $o.Path
    $verInfo = $item.VersionInfo
    if ([string]$verInfo.ProductVersion -notlike "$version*") {
        throw "Version resource mismatch for $($o.Name): '$($verInfo.ProductVersion)' != '$version'"
    }
    Write-Host ("{0}  {1} bytes  FileVersion {2}  ProductVersion {3}" -f $o.Name, $item.Length, $verInfo.FileVersion, $verInfo.ProductVersion)
}

if ($CompileOnly) {
    Write-Step "CompileOnly done (bin not modified)"
    exit 0
}

if ($Release) {
    Write-Step "Release packaging (compile output only; bin and running services untouched)"
    $releaseScript = Join-Path $PSScriptRoot 'release.ps1'
    if (-not (Test-Path -LiteralPath $releaseScript)) { throw "Release script not found: $releaseScript" }
    & $releaseScript -BaseDir $base -Version $version -BuildDir $buildDir
    Write-Step "Release done (bin not modified)"
    exit 0
}

$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$archiveRoot = Join-Path $base '.build\exe_archive'
$archiveDir = Join-Path $archiveRoot $stamp
New-Item -ItemType Directory -Force -Path $archiveRoot | Out-Null
New-Item -ItemType Directory -Force -Path $binDir | Out-Null
New-Item -ItemType Directory -Force -Path $archiveDir | Out-Null

Write-Step "Updating bin (old exe archived to .build\exe_archive\$stamp)"
foreach ($o in $outputs) {
    $target = Join-Path $binDir $o.Name
    if (Test-Path -LiteralPath $target) {
        Copy-Item -LiteralPath $target -Destination (Join-Path $archiveDir $o.Name) -Force
    }
    Copy-Item -LiteralPath $o.Path -Destination $target -Force
    $item = Get-Item -LiteralPath $target
    $hash = Get-SHA256 $target
    $check = $item.VersionInfo.ProductVersion
    if ([string]$check -notlike "$version*") {
        throw "Installed binary version mismatch: $($o.Name) -> $check"
    }
    Write-Host ("{0}  {1} bytes  v{2}  SHA256 {3}" -f $item.Name, $item.Length, $check, $hash)
}

# bin 里不再堆叠 *_旧版_*.exe；旧文件统一在上面归档
Get-ChildItem -LiteralPath $binDir -File -Filter '*旧版*.exe' -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue

# 只保留最近 5 组归档，避免历史版本越积越多
$oldArchives = @(Get-ChildItem -LiteralPath $archiveRoot -Directory -ErrorAction SilentlyContinue |
    Sort-Object Name -Descending)
if ($oldArchives.Count -gt 5) {
    $oldArchives | Select-Object -Skip 5 | ForEach-Object {
        Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue
    }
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
        'VERSION','0-一键使用.bat','1-初始化配置.bat','2-启动电脑FTP.bat','3-停止电脑FTP.bat',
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
    # 工具链的 PATH 只给编译用；别让子进程里的 ping 解析到 w64devkit 的 busybox 版本
    $savedPath = $env:PATH
    $tcNorm = $toolchain.TrimEnd('\').ToLowerInvariant()
    $env:PATH = (($savedPath -split ';') | Where-Object { $_ -and $_.TrimEnd('\').ToLowerInvariant() -ne $tcNorm }) -join ';'
    try {
        & cmd.exe /c "`"$base\4-重启服务.bat`" --no-pause"
        $restartCode = $LASTEXITCODE
    } finally {
        $env:PATH = $savedPath
    }
    if ($restartCode -ne 0) {
        throw "Service restart failed ($restartCode)."
    }
    if ($restoreConsole) {
        Start-Process -FilePath (Join-Path $binDir 'anytime_console.exe') -WorkingDirectory $base
    }
} elseif ($restoreConsole) {
    Write-Step "Restarting console"
    Start-Process -FilePath (Join-Path $binDir 'anytime_console.exe') -WorkingDirectory $base
}

Write-Step "Done"
Write-Host "Binaries are in $binDir (version $version)"
