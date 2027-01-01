# ADB-FTP PE Anytime by土狗 — 一键发布打包与发布前脱敏检查
# 通常由 scripts\build_program.ps1 -Release 调用；也可以在本机已编译 .build\out 后单独执行。
param(
    [string]$BaseDir = '',
    [string]$Version = '',
    [string]$BuildDir = ''
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

if (-not $BaseDir) { $BaseDir = Split-Path -Parent $PSScriptRoot }
if (-not $Version) { $Version = (Get-Content -LiteralPath (Join-Path $BaseDir 'VERSION') -Raw).Trim() }
if (-not $BuildDir) { $BuildDir = Join-Path $BaseDir '.build\out' }

if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "VERSION 格式不正确：$Version" }
if (-not (Test-Path -LiteralPath (Join-Path $BaseDir 'src\console\main.cpp'))) {
    throw "项目根目录不正确：$BaseDir"
}
if (-not (Test-Path -LiteralPath $BuildDir)) {
    throw "未找到编译输出：$BuildDir，请先执行 scripts\build_program.ps1 -Release"
}

$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$releaseRoot = Join-Path $BaseDir "GitHub发布\Release附件\v$Version"
$sourceName = "ADB-FTP-PE-Anytime_脱敏_v${Version}_$stamp"
$sourceRoot = Join-Path $BaseDir "GitHub发布\$sourceName"
$workRoot = Join-Path $BaseDir ".build\release\$stamp"
$fullStage = Join-Path $workRoot 'full'
$reportPath = Join-Path $BaseDir "GitHub发布\发布检查报告_v${Version}_$stamp.txt"
$utf8NoBom = New-Object Text.UTF8Encoding($false)

function Write-Step([string]$text) {
    Write-Host ""
    Write-Host "== $text ==" -ForegroundColor Cyan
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

function Ensure-Parent([string]$path) {
    $dir = Split-Path -Parent $path
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
}

function Copy-TreeFiltered {
    param(
        [Parameter(Mandatory)][string]$From,
        [Parameter(Mandatory)][string]$To,
        [string]$ExcludeRegex = ''
    )
    if (-not (Test-Path -LiteralPath $From)) { return 0 }
    $count = 0
    $fromFull = (Resolve-Path -LiteralPath $From).Path.TrimEnd('\')
    Get-ChildItem -LiteralPath $fromFull -Recurse -File -Force | ForEach-Object {
        $rel = $_.FullName.Substring($fromFull.Length + 1)
        if ($ExcludeRegex -and ($rel -match $ExcludeRegex)) { return }
        $dst = Join-Path $To $rel
        Ensure-Parent $dst
        Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
        $count++
    }
    return $count
}

function Copy-RelativeFile {
    param([string]$FromRoot, [string]$Rel, [string]$ToRoot)
    $src = Join-Path $FromRoot $Rel
    if (-not (Test-Path -LiteralPath $src)) { throw "发布所需文件缺失：$Rel" }
    $dst = Join-Path $ToRoot $Rel
    Ensure-Parent $dst
    Copy-Item -LiteralPath $src -Destination $dst -Force
}

function Read-IniMap([string]$path) {
    $map = @{}
    if (-not (Test-Path -LiteralPath $path)) { return $map }
    foreach ($line in (Get-Content -LiteralPath $path -Encoding UTF8)) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#') -or $t.StartsWith(';')) { continue }
        $i = $t.IndexOf('=')
        if ($i -le 0) { continue }
        $map[$t.Substring(0, $i).Trim()] = $t.Substring($i + 1).Trim()
    }
    return $map
}

function Get-TextFiles([string]$root) {
    $exts = @('.md','.txt','.cpp','.h','.html','.bat','.sh','.ps1','.py','.vbs','.conf','.prop',
              '.xml','.java','.kts','.ini','.json','.yml','.yaml','.rc','.properties')
    Get-ChildItem -LiteralPath $root -Recurse -File -Force | Where-Object {
        ($exts -contains $_.Extension.ToLowerInvariant()) -or ($_.Name -eq '.gitignore')
    }
}

# ---------------------------------------------------------------------------
# 1. 组装发布前的敏感词清单（从本机配置与运行数据动态读取，不写死在脚本里）
# ---------------------------------------------------------------------------
$secretSet = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
function Add-SecretTerm([string]$value) {
    if ($null -eq $value) { return }
    $v = $value.Trim()
    if ($v.Length -lt 4) { return }
    [void]$secretSet.Add($v)
}

$cfg = Read-IniMap (Join-Path $BaseDir 'config.ini')
foreach ($k in @('FTP_USER','FTP_PASSWORD','DEVICE_SERIAL','DEVICE_MODEL')) {
    if ($cfg.ContainsKey($k)) { Add-SecretTerm $cfg[$k] }
}
$pc = Read-IniMap (Join-Path $BaseDir 'data\pc_id.ini')
foreach ($k in @('PC_ID','PC_NAME','MACHINE_GUID')) {
    if ($pc.ContainsKey($k)) { Add-SecretTerm $pc[$k] }
}
$mountsPath = Join-Path $BaseDir 'data\mounts.ini'
if (Test-Path -LiteralPath $mountsPath) {
    foreach ($line in (Get-Content -LiteralPath $mountsPath -Encoding UTF8)) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#') -or $t.StartsWith(';')) { continue }
        $i = $t.IndexOf('=')
        if ($i -gt 0) { Add-SecretTerm $t.Substring(0, $i) }
    }
}
$ftpInfo = Read-IniMap (Join-Path $BaseDir 'data\ftp_info.txt')
foreach ($k in @('IP','FTP_USER')) {
    if ($ftpInfo.ContainsKey($k)) { Add-SecretTerm $ftpInfo[$k] }
}
if ($env:USERPROFILE) {
    Add-SecretTerm $env:USERPROFILE
    Add-SecretTerm ($env:USERPROFILE -replace '\\','/')
}
if ($env:COMPUTERNAME) { Add-SecretTerm $env:COMPUTERNAME }
Add-SecretTerm $BaseDir
Add-SecretTerm ($BaseDir -replace '\\','/')
Add-SecretTerm ('xwechat' + '_files')
Add-SecretTerm ('RW' + 'Temp')

$secretTerms = @($secretSet | Sort-Object { $_.Length } -Descending)
$secretRegex = $null
if ($secretTerms.Count -gt 0) {
    $pattern = ($secretTerms | ForEach-Object { [regex]::Escape($_) }) -join '|'
    $secretRegex = New-Object regex($pattern, [Text.RegularExpressions.RegexOptions]::IgnoreCase)
}
$deviceRegex = New-Object regex('(?<![A-Za-z0-9])(?:K70\s*Pro|K70Pro|K70)(?![A-Za-z0-9])|(?<![A-Za-z0-9])MI[\s_]*PAD(?![A-Za-z0-9])|米板|23117RK66C', [Text.RegularExpressions.RegexOptions]::IgnoreCase)
$deviceDocRegex = New-Object regex('(?<![A-Za-z0-9])(?:K70\s*Pro|K70Pro|K70)(?![A-Za-z0-9])', [Text.RegularExpressions.RegexOptions]::IgnoreCase)
$padDocRegex = New-Object regex('(?<![A-Za-z0-9])MI[\s_]*PAD(?![A-Za-z0-9])|米板', [Text.RegularExpressions.RegexOptions]::IgnoreCase)
$demoIpRegex = New-Object regex('192\.168\.1\.(?:100|101|102)')
$privateIpRegex = New-Object regex('(?<![\d.])(?:10\.\d{1,3}\.\d{1,3}\.\d{1,3}|192\.168\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})(?![\d.])')

function Replace-RegexText([string]$text, [regex]$rx, [string]$replacement) {
    if (-not $rx -or -not $text) { return $text }
    return $rx.Replace($text, [Text.RegularExpressions.MatchEvaluator]{ param($m) $replacement })
}

function Sanitize-DocText([string]$text) {
    if (-not $text) { return $text }
    $t = $text
    $t = $deviceDocRegex.Replace($t, [Text.RegularExpressions.MatchEvaluator]{ param($m) '手机' })
    $t = $padDocRegex.Replace($t, [Text.RegularExpressions.MatchEvaluator]{ param($m) '平板' })
    if ($secretRegex) { $t = $secretRegex.Replace($t, [Text.RegularExpressions.MatchEvaluator]{ param($m) '<已脱敏>' }) }
    $t = $privateIpRegex.Replace($t, [Text.RegularExpressions.MatchEvaluator]{
        param($m)
        if ($demoIpRegex.IsMatch($m.Value)) { return $m.Value }
        return '192.168.x.x'
    })
    return $t
}

function Sanitize-DocsInTree([string]$root) {
    $changed = 0
    foreach ($f in (Get-TextFiles $root)) {
        if ($f.Extension.ToLowerInvariant() -notin @('.md','.txt')) { continue }
        $before = [IO.File]::ReadAllText($f.FullName, [Text.Encoding]::UTF8)
        $after = Sanitize-DocText $before
        if ($after -ne $before) {
            [IO.File]::WriteAllText($f.FullName, $after, $utf8NoBom)
            $changed++
        }
    }
    return $changed
}

function Apply-KnownSourceSanitizers([string]$root) {
    # 公开源码中不保留个人设备型号映射、历史串号示例、签名口令和带设备名的旧计划任务名
    $ftpServer = Join-Path $root 'src\daemon\ftp_server.cpp'
    if (Test-Path -LiteralPath $ftpServer) {
        $t = [IO.File]::ReadAllText($ftpServer, [Text.Encoding]::UTF8)
        $t = [regex]::Replace($t, '(?m)^\s*if \(ContainsI\(model, L"MI[_ ]PAD"\).*\r?\n', '')
        $t = [regex]::Replace($t, '(?m)^\s*if \(ContainsI\(model, L"23117RK66C"\).*\r?\n', '')
        $t = $t.Replace(' || ContainsI(label, L"k70Pro")', '')
        [IO.File]::WriteAllText($ftpServer, $t, $utf8NoBom)
    }

    $buildApk = Join-Path $root 'scripts\build_apk.ps1'
    if (Test-Path -LiteralPath $buildApk) {
        $t = [IO.File]::ReadAllText($buildApk, [Text.Encoding]::UTF8)
        $t = $t.Replace('# 用法：powershell -ExecutionPolicy Bypass -File scripts\build_apk.ps1',
                        '# 用法：设置 ADBFP_KEYSTORE_PASS 后执行 powershell -ExecutionPolicy Bypass -File scripts\build_apk.ps1')
        if ($t -notmatch '公开仓库不提供') {
            $t = [regex]::Replace($t, '(?m)^(# 工具链：[^\r\n]*)$',
                [Text.RegularExpressions.MatchEvaluator]{ param($m) $m.Groups[1].Value + "`n# 签名密钥需自备并放到 tools\webui\hostapp\tugou-fix.keystore（公开仓库不提供）" })
        }
        $t = [regex]::Replace($t, '--ks-pass pass:[^\s"]+ --key-pass pass:[^\s"]+', '--ks-pass "pass:$KsPass" --key-pass "pass:$KsPass"')
        if ($t -notmatch 'ADBFP_KEYSTORE_PASS（签名密钥口令）') {
            $t = [regex]::Replace($t, '(?m)^(\s*)(& \$java -jar \$apksigner sign )',
                [Text.RegularExpressions.MatchEvaluator]{
                    param($m)
                    $indent = $m.Groups[1].Value
                    return $indent + '$KsPass = $env:ADBFP_KEYSTORE_PASS' + "`n" +
                           $indent + "if (-not `$KsPass) { throw '请先设置环境变量 ADBFP_KEYSTORE_PASS（签名密钥口令）' }" + "`n" +
                           $indent + $m.Groups[2].Value
                })
        }
        [IO.File]::WriteAllText($buildApk, $t, $utf8NoBom)
    }

    foreach ($rel in @('scripts\install_guard.ps1','scripts\stop_all.ps1','scripts\uninstall.ps1')) {
        $fp = Join-Path $root $rel
        if (Test-Path -LiteralPath $fp) {
            $t = [IO.File]::ReadAllText($fp, [Text.Encoding]::UTF8).Replace('K70Pro_', 'ADB-FTP_')
            [IO.File]::WriteAllText($fp, $t, $utf8NoBom)
        }
    }

    # 注释里的历史串号示例按敏感词清单打码；正文代码不静默改写，交给扫描直接拦截
    foreach ($f in (Get-TextFiles $root)) {
        if ($f.Extension.ToLowerInvariant() -notin @('.cpp','.h','.ps1','.py','.html','.java','.kts')) { continue }
        if (-not $secretRegex) { continue }
        $lines = [IO.File]::ReadAllLines($f.FullName, [Text.Encoding]::UTF8)
        $changed = $false
        for ($i = 0; $i -lt $lines.Count; $i++) {
            $line = $lines[$i]
            $trim = $line.TrimStart()
            if ($trim.StartsWith('//') -or $trim.StartsWith('#') -or $trim.StartsWith('*')) {
                if ($secretRegex.IsMatch($line)) {
                    $lines[$i] = $secretRegex.Replace($line, [Text.RegularExpressions.MatchEvaluator]{ param($m) '<已脱敏>' })
                    $changed = $true
                }
            }
        }
        if ($changed) { [IO.File]::WriteAllLines($f.FullName, $lines, $utf8NoBom) }
    }
}

function Scan-ReleaseTree([string]$root, [string]$label) {
    $hits = New-Object System.Collections.Generic.List[string]
    $textCount = 0
    foreach ($f in (Get-TextFiles $root)) {
        $textCount++
        $rel = $f.FullName.Substring($root.Length + 1)
        $isSanitizer = ($rel -ieq 'scripts\release.ps1')
        $text = [IO.File]::ReadAllText($f.FullName, [Text.Encoding]::UTF8)
        $lines = $text -split "`r?`n"
        for ($i = 0; $i -lt $lines.Count; $i++) {
            $line = $lines[$i]
            if ($secretRegex -and $secretRegex.IsMatch($line)) {
                $hits.Add("${rel}:$($i+1): 命中本机敏感词")
                continue
            }
            if ($isSanitizer) { continue }
            if ($deviceRegex.IsMatch($line)) {
                $hits.Add("${rel}:$($i+1): 命中设备名/型号关键词")
            }
            $isVendorMeta = ($rel -match '^(?i)tools\\(?:dotnet9|platform-tools|AndroidFiles)\\')
            if (-not $isVendorMeta) {
                foreach ($m in $privateIpRegex.Matches($line)) {
                    if (-not $demoIpRegex.IsMatch($m.Value)) {
                        $hits.Add("${rel}:$($i+1): 命中局域网 IP")
                    }
                }
            }
        }
    }
    $binaryBad = @()
    foreach ($f in (Get-ChildItem -LiteralPath $root -Recurse -File -Force)) {
        $rel = $f.FullName.Substring($root.Length + 1)
        if ($rel -match '(?i)(?:^|\\)(?:config\.ini|pc_id\.ini|ftp_info\.txt|mounts\.ini|mounts_status\.txt|children\.ini|rename_state\.txt|电脑端|data|logs)(?:\\|$)' -or
            $rel -match '(?i)\.(?:keystore|jks|p12|pfx|pem|key|log|tmp|bak)$' -or
            $rel -match '(?i)(?:^|\\)签名说明\.txt$') {
            $binaryBad += ($rel + ': 不应出现在发布包中的本机/密钥文件')
        }
    }
    $report = New-Object System.Collections.Generic.List[string]
    $report.Add("[$label] 文本文件扫描：$textCount 个")
    if ($hits.Count -eq 0 -and $binaryBad.Count -eq 0) {
        $report.Add("[$label] 脱敏检查：通过（未发现本机敏感词、设备名/型号、局域网 IP 或禁止文件）")
        return $report
    }
    $report.Add("[$label] 脱敏检查：未通过，共 $($hits.Count + $binaryBad.Count) 处")
    foreach ($h in ($hits | Select-Object -First 40)) { $report.Add("  $h") }
    foreach ($h in ($binaryBad | Select-Object -First 40)) { $report.Add("  $h") }
    throw ($report -join "`n")
}

# ---------------------------------------------------------------------------
# 2. 组装“脱敏源码树”
# ---------------------------------------------------------------------------
Write-Step "组装脱敏源码树：$sourceName"
New-Item -ItemType Directory -Force -Path $sourceRoot | Out-Null
New-Item -ItemType Directory -Force -Path $fullStage | Out-Null

$gitignore = @'
# 本机配置与运行时数据
config.ini
config.local.ini
*.local.ini
data/
logs/
电脑端/
ADB-FTP PE Anytime_备份/
备份/
legacy_backup/
pc_id.ini
drive_names.ini
endpoints.txt
ftp_info.txt
mounts.ini
mounts_status.txt
children.ini
rename_state.txt
*.img

# 大型第三方组件与编译成品（请通过 Releases 提供）
tools/
bin/
*.zip
*.msi
*.exe
*.dll
*.apk
*.log
*.keystore
*.jks

# 本地截图 / 壁纸（避免泄露设备名、IP、密码；docs/images 下可放干净截图）
说明/
本地截图_*
Screenshot_*
*.img

# Android 构建产物
android-app/.gradle/
android-app/**/build/
android-app/build-manual/
android-app/local.properties

# 编辑器与系统文件
.vscode/
.idea/
Thumbs.db
desktop.ini
.DS_Store
*.swp
'@
[IO.File]::WriteAllText((Join-Path $sourceRoot '.gitignore'), $gitignore, $utf8NoBom)

$topAll = @(
    '0-一键使用.bat','1-初始化配置.bat','2-启动电脑FTP.bat','3-停止电脑FTP.bat',
    '4-重启服务.bat','5-桌面控制台.bat','6-构建程序.bat','7-一键备份.bat',
    '8-一键卸载.bat','9-停止全部.bat','LICENSE','README.md','README_使用说明_by土狗.txt',
    '第三方组件与许可_by土狗.txt','config.template.ini','VERSION'
)
foreach ($f in $topAll) { Copy-RelativeFile $BaseDir $f $sourceRoot }

$notesName = "发布说明_v$Version.md"
$notesSrc = Join-Path $BaseDir "docs\$notesName"
if (-not (Test-Path -LiteralPath $notesSrc)) {
    throw "缺少发布说明草稿：docs\$notesName（请先写好 v$Version 发布说明）"
}
Copy-Item -LiteralPath $notesSrc -Destination (Join-Path $sourceRoot $notesName) -Force

Copy-RelativeFile $BaseDir '网页控制台\index.html' $sourceRoot | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir 'src') (Join-Path $sourceRoot 'src') '(?i)(\\|^)(?:\.build|build|obj|.*\.o|.*\.exe|.*\.res|.*\.log)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir 'docs') (Join-Path $sourceRoot 'docs') '(?i)(\\|^)(?:本地截图_.*|说明|.*\.log|.*\.tmp)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir '演示脚本') (Join-Path $sourceRoot '演示脚本') '(?i).*\.(?:log|tmp)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir 'magisk') (Join-Path $sourceRoot 'magisk') '(?i)(\\|^)(?:\.git|webroot\\index\.html\.bak|.*\.log|.*\.tmp)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir 'android-app') (Join-Path $sourceRoot 'android-app') '(?i)(\\|^)(?:build-manual|build|\.gradle|local\.properties|.*\.apk|.*\.dex|.*\.class|.*\.zip)(\\|$)' | Out-Null

# 公开脚本：保留构建与发布脚本，源码树里全带；运行包里再单独筛运行期脚本
Get-ChildItem -LiteralPath (Join-Path $BaseDir 'scripts') -File | Where-Object {
    $_.Extension.ToLowerInvariant() -in @('.ps1','.py','.vbs') -and $_.Name -notmatch '(?i)\.log$'
} | ForEach-Object {
    $dst = Join-Path $sourceRoot ("scripts\" + $_.Name)
    Ensure-Parent $dst
    Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
}

# WebUI 宿主源码（不带签名密钥和成品 APK）
$hostSrc = Join-Path $BaseDir 'tools\webui\hostapp'
if (Test-Path -LiteralPath $hostSrc) {
    Copy-TreeFiltered $hostSrc (Join-Path $sourceRoot 'webui-host') `
        '(?i)(\\|^)(?:tugou[^\\]*\.keystore|.*\.jks|.*\.apk|签名说明\.txt|.*\.class|.*\.dex|.*\.log)$' | Out-Null
}

Apply-KnownSourceSanitizers $sourceRoot
$docChanged = Sanitize-DocsInTree $sourceRoot

# ---------------------------------------------------------------------------
# 3. 组装“完整运行包”（脱敏：无 config.ini / data / logs / 密钥）
# ---------------------------------------------------------------------------
Write-Step "组装完整运行包（脱敏）"
$pkgBin = Join-Path $fullStage 'bin'
New-Item -ItemType Directory -Force -Path $pkgBin | Out-Null
foreach ($exeName in @('anytime_console.exe','anytime_daemon.exe','anytime_ctl.exe')) {
    $src = Join-Path $BuildDir $exeName
    if (-not (Test-Path -LiteralPath $src)) { throw "编译输出缺失：$src" }
    $item = Get-Item -LiteralPath $src
    if ([string]$item.VersionInfo.ProductVersion -notlike "$Version*") {
        throw "$exeName 版本不匹配：'$($item.VersionInfo.ProductVersion)' != '$Version'"
    }
    Copy-Item -LiteralPath $src -Destination (Join-Path $pkgBin $exeName) -Force
}

# 运行期脚本（不包含开发用 build/release 脚本）
$runtimeScripts = @(
    'backup_project.ps1','detect_devices_hw.ps1','embed_web_asset.py','ensure_firewall.ps1',
    'ensure_winfsp.ps1','install_guard.ps1','pc_heartbeat_hidden.vbs','pc_heartbeat.ps1',
    'push_legacy_module.ps1','refresh_ftp_info.ps1','save_config.ps1','stop_all.ps1','uninstall.ps1'
)
$pkgScripts = Join-Path $fullStage 'scripts'
New-Item -ItemType Directory -Force -Path $pkgScripts | Out-Null
foreach ($s in $runtimeScripts) {
    $src = Join-Path $BaseDir "scripts\$s"
    if (Test-Path -LiteralPath $src) {
        Copy-Item -LiteralPath $src -Destination (Join-Path $pkgScripts $s) -Force
    }
}

$topRuntime = @(
    '0-一键使用.bat','1-初始化配置.bat','2-启动电脑FTP.bat','3-停止电脑FTP.bat',
    '4-重启服务.bat','5-桌面控制台.bat','7-一键备份.bat','8-一键卸载.bat','9-停止全部.bat',
    'LICENSE','README.md','README_使用说明_by土狗.txt','第三方组件与许可_by土狗.txt',
    'config.template.ini','VERSION'
)
foreach ($f in $topRuntime) { Copy-RelativeFile $BaseDir $f $fullStage }

$pkgDocs = Join-Path $fullStage 'docs'
New-Item -ItemType Directory -Force -Path $pkgDocs | Out-Null
Copy-Item -LiteralPath $notesSrc -Destination (Join-Path $pkgDocs $notesName) -Force
Copy-TreeFiltered (Join-Path $BaseDir 'docs') $pkgDocs '(?i)(\\|^)(?:发布说明_v.*|本地截图_.*|说明|.*\.log|.*\.tmp)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir '网页控制台') (Join-Path $fullStage '网页控制台') '(?i).*\.(?:log|tmp|bak)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir '演示脚本') (Join-Path $fullStage '演示脚本') '(?i).*\.(?:log|tmp|bak)$' | Out-Null
Copy-TreeFiltered (Join-Path $BaseDir 'tools') (Join-Path $fullStage 'tools') `
    '(?i)(\\|^)(?:.*\.(?:keystore|jks|p12|pfx|pem|key|log|tmp|bak)|签名说明\.txt|.*旧版.*|local\.properties|config\.ini|pc_id\.ini|ftp_info\.txt|mounts\.ini|mounts_status\.txt)$' | Out-Null

Apply-KnownSourceSanitizers $fullStage
$docChanged += Sanitize-DocsInTree $fullStage

# ---------------------------------------------------------------------------
# 4. 脱敏检查
# ---------------------------------------------------------------------------
Write-Step "发布前脱敏检查"
$report = New-Object System.Collections.Generic.List[string]
$report.Add("ADB-FTP PE Anytime v$Version 发布检查报告（$stamp）")
$report.Add("完整包：bin / tools / scripts / 网页控制台 / docs / 演示脚本 / 顶层脚本与文档；不含 config.ini、data、logs、签名密钥")
$report.Add("源码树：$sourceName")
$report.Add("文档自动脱敏：$docChanged 处（源码树与完整运行包内的文档副本，仅改发布副本，不动本地原文）")
$report.Add("")
$report.AddRange([string[]](Scan-ReleaseTree $sourceRoot '源码树'))
$report.AddRange([string[]](Scan-ReleaseTree $fullStage '完整运行包'))
$report.Add("")
$report.Add("脱敏检查：全部通过")

# ---------------------------------------------------------------------------
# 5. 打包、复制附件、生成 SHA256 与清单
# ---------------------------------------------------------------------------
Write-Step "打包并生成发布附件"
New-Item -ItemType Directory -Force -Path $releaseRoot | Out-Null
$pkgZipName = "ADB-FTP-PE-Anytime_v$Version.zip"
$srcZipName = "ADB-FTP-PE-Anytime_Source_v$Version.zip"
$pkgZip = Join-Path $releaseRoot $pkgZipName
$srcZip = Join-Path $releaseRoot $srcZipName
foreach ($z in @($pkgZip, $srcZip)) {
    if (Test-Path -LiteralPath $z) { Remove-Item -LiteralPath $z -Force }
}
[IO.Compression.ZipFile]::CreateFromDirectory($fullStage, $pkgZip, [IO.Compression.CompressionLevel]::Optimal, $false)
[IO.Compression.ZipFile]::CreateFromDirectory($sourceRoot, $srcZip, [IO.Compression.CompressionLevel]::Optimal, $false)

# 压缩包内容复查：确认没有把本机配置或密钥打进去
function Assert-ZipClean([string]$zipPath) {
    $archive = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($entry in $archive.Entries) {
            $n = $entry.FullName
            if ($n -match '(?i)(^|/)(config\.ini|pc_id\.ini|ftp_info\.txt|mounts\.ini|mounts_status\.txt|children\.ini|rename_state\.txt)(/|$)' -or
                $n -match '(?i)\.(?:keystore|jks|p12|pfx|pem|key|log)$' -or
                $n -match '(?i)(^|/)签名说明\.txt$') {
                throw "压缩包包含不应发布的文件：$zipPath -> $n"
            }
        }
    } finally { $archive.Dispose() }
}
Assert-ZipClean $pkgZip
Assert-ZipClean $srcZip

# 沿用已发布的移动端附件；本版本电脑端更新不重编 APK/模块
$mobileAssets = @(
    @{ Src = '发布\apk\ADB-FTP PE Anytime_双模式_by土狗_v2.2.0.apk'; Dst = 'ADB-FTP-PE-Anytime-APK_v2.2.0.apk'; Note = '双模式 APK（本版本沿用 v2.2.0）' },
    @{ Src = '发布\模块\ADB-FTP PE Anytime_Magisk_Root版_v2.2.9_壁纸修复_by土狗.zip'; Dst = 'ADB-FTP-PE-Anytime-Magisk_Root_v2.2.9.zip'; Note = 'Magisk Root 模块（本版本沿用 v2.2.9 壁纸修复版）' },
    @{ Src = '发布\模块\ADB-FTP PE Anytime_Magisk_ADB版_v2.2.9_壁纸修复_by土狗.zip'; Dst = 'ADB-FTP-PE-Anytime-Magisk_ADB_v2.2.9.zip'; Note = 'Magisk ADB 模块（本版本沿用 v2.2.9 壁纸修复版）' },
    @{ Src = 'tools\webui\hostapp\ADB-FTP WebUI_by土狗_v1.2.apk'; Dst = 'ADB-FTP-PE-Anytime-WebUI_v1.2.apk'; Note = 'WebUI 宿主（沿用 v1.2）' }
)
$assetRows = New-Object System.Collections.Generic.List[object]
foreach ($a in $mobileAssets) {
    $src = Join-Path $BaseDir $a.Src
    if (-not (Test-Path -LiteralPath $src)) { throw "移动端发布附件缺失：$($a.Src)" }
    $dst = Join-Path $releaseRoot $a.Dst
    Copy-Item -LiteralPath $src -Destination $dst -Force
    $assetRows.Add([pscustomobject]@{ Name = $a.Dst; Path = $dst; Note = $a.Note })
}
$assetRows.Insert(0, [pscustomobject]@{ Name = $pkgZipName; Path = $pkgZip; Note = '完整运行包（脱敏，含三个 v' + $Version + ' 电脑端 exe）' })
$assetRows.Insert(1, [pscustomobject]@{ Name = $srcZipName; Path = $srcZip; Note = '公开源码树（脱敏，可解压覆盖仓库）' })

$releaseNotesDst = Join-Path $releaseRoot "ReleaseNotes_v$Version.md"
Copy-Item -LiteralPath $notesSrc -Destination $releaseNotesDst -Force
$assetRows.Add([pscustomobject]@{ Name = "ReleaseNotes_v$Version.md"; Path = $releaseNotesDst; Note = 'GitHub Release 正文' })

$sumsPath = Join-Path $releaseRoot "SHA256SUMS_v$Version.txt"
$sumLines = New-Object System.Collections.Generic.List[string]
foreach ($row in $assetRows) {
    $sha = Get-SHA256 $row.Path
    $size = (Get-Item -LiteralPath $row.Path).Length
    $sumLines.Add("$sha  $($row.Name)")
    $row | Add-Member -NotePropertyName SHA256 -NotePropertyValue $sha
    $row | Add-Member -NotePropertyName Bytes -NotePropertyValue $size
}
[IO.File]::WriteAllLines($sumsPath, $sumLines, $utf8NoBom)

$report.Add("")
$report.Add("发布附件目录：$releaseRoot")
$report.Add("脱敏源码树：$sourceRoot")
foreach ($row in $assetRows) {
    $report.Add(("  {0}  {1} bytes  {2}  {3}" -f $row.Name, $row.Bytes, $row.SHA256, $row.Note))
}
$report.Add("  SHA256SUMS_v$Version.txt（含以上全部附件哈希）")
[IO.File]::WriteAllLines($reportPath, $report, $utf8NoBom)

Remove-Item -LiteralPath $workRoot -Recurse -Force -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "Release 附件目录：$releaseRoot" -ForegroundColor Green
foreach ($row in $assetRows) {
    Write-Host ("  {0}  {1} bytes" -f $row.Name, $row.Bytes)
    Write-Host ("    SHA256 {0}" -f $row.SHA256)
}
Write-Host ("清单：{0}" -f $sumsPath)
Write-Host ("脱敏源码树：{0}" -f $sourceRoot)
Write-Host ("检查报告：{0}" -f $reportPath)
Write-Host "Release 打包完成：全部脱敏检查通过。" -ForegroundColor Green
