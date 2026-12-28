# ADB-FTP PE Anytime by土狗 — 无 Gradle 的 APK 构建脚本
# 工具链：.toolchain\android（JDK 17 + build-tools 33.0.3 + platform-33 android.jar）
# 用法：设置 ADBFP_KEYSTORE_PASS 后执行 powershell -ExecutionPolicy Bypass -File scripts\build_apk.ps1
# 签名密钥需自备并放到 tools\webui\hostapp\tugou-fix.keystore（公开仓库不提供）
$ErrorActionPreference = 'Stop'
$Root = Split-Path $PSScriptRoot -Parent
$App = Join-Path $Root 'android-app'
$Src = Join-Path $App 'app\src\main'
$Tool = Join-Path $Root '.toolchain\android'
$Jdk = Join-Path $Tool 'jdk17\jdk-17.0.21.1+2'
$Bt = Join-Path $Tool 'build-tools\android-13'
$AndroidJar = Join-Path $Tool 'platform-34\android-34\android.jar'
$ShizukuApi = Join-Path $Tool 'shizuku\api.jar'
$ShizukuProvider = Join-Path $Tool 'shizuku\provider.jar'
$ShizukuAidl = Join-Path $Tool 'shizuku\aidl.jar'
$ShizukuShared = Join-Path $Tool 'shizuku\shared.jar'
$AnnotationJar = Join-Path $Tool 'shizuku\annotation.jar'
$LambdaStubs = Join-Path $Bt 'core-lambda-stubs.jar'
$Keystore = Join-Path $Root 'tools\webui\hostapp\tugou-fix.keystore'
$Build = Join-Path $App 'build-manual'
$OutDir = Join-Path $Root '发布\apk'
$VersionName = '2.2.0'
$VersionCode = 4
$OutApk = Join-Path $OutDir ('ADB-FTP PE Anytime_双模式_by土狗_v' + $VersionName + '.apk')

foreach ($f in @(
    (Join-Path $Jdk 'bin\javac.exe'),
    (Join-Path $Bt 'aapt2.exe'),
    (Join-Path $Bt 'lib\d8.jar'),
    (Join-Path $Bt 'lib\apksigner.jar'),
    $AndroidJar, $ShizukuApi, $ShizukuProvider, $ShizukuAidl, $ShizukuShared, $AnnotationJar, $LambdaStubs, $Keystore
)) {
    if (-not (Test-Path -LiteralPath $f)) { throw "缺少构建工具：$f" }
}

if (Test-Path -LiteralPath $Build) { Remove-Item -LiteralPath $Build -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $Build 'gen'), (Join-Path $Build 'classes'), (Join-Path $Build 'dex'), $OutDir | Out-Null

$java = Join-Path $Jdk 'bin\java.exe'
$javac = Join-Path $Jdk 'bin\javac.exe'
$aapt2 = Join-Path $Bt 'aapt2.exe'
$d8 = Join-Path $Bt 'lib\d8.jar'
$apksigner = Join-Path $Bt 'lib\apksigner.jar'
$zipalign = Join-Path $Bt 'zipalign.exe'

Write-Host '[1/6] aapt2 compile/link ...'
# 把模块最新 WebUI 同步进 APK 内置兜底页面
$modPage = Join-Path $Root 'magisk\webroot\index.html'
if (Test-Path -LiteralPath $modPage) { Copy-Item -LiteralPath $modPage -Destination (Join-Path $Src 'assets\module_index.html') -Force }
& $aapt2 compile --dir (Join-Path $Src 'res') -o (Join-Path $Build 'res.zip')
if ($LASTEXITCODE -ne 0) { throw 'aapt2 compile 失败' }
$baseApk = Join-Path $Build 'base.apk'
# aapt2 直接 link 不会做 Gradle 的 manifest 占位符替换，这里在构建目录生成一份临时 Manifest
$manifestText = Get-Content -LiteralPath (Join-Path $Src 'AndroidManifest.xml') -Raw -Encoding UTF8
$manifestText = $manifestText.Replace('<manifest xmlns:android="http://schemas.android.com/apk/res/android">', '<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="com.tugou.adbfp">')
$manifestText = $manifestText.Replace('${applicationId}', 'com.tugou.adbfp')
$manifestPath = Join-Path $Build 'AndroidManifest.xml'
Set-Content -LiteralPath $manifestPath -Value $manifestText -Encoding UTF8 -NoNewline
& $aapt2 link -I $AndroidJar --manifest $manifestPath -A (Join-Path $Src 'assets') --java (Join-Path $Build 'gen') --min-sdk-version 25 --target-sdk-version 34 --version-code $VersionCode --version-name $VersionName -o $baseApk (Join-Path $Build 'res.zip') --auto-add-overlay
if ($LASTEXITCODE -ne 0) { throw 'aapt2 link 失败' }

Write-Host '[2/6] javac ...'
$javaFiles = @()
$javaFiles += Get-ChildItem -LiteralPath (Join-Path $Src 'java') -Recurse -Filter *.java | Select-Object -ExpandProperty FullName
$javaFiles += Get-ChildItem -LiteralPath (Join-Path $Build 'gen') -Recurse -Filter *.java | Select-Object -ExpandProperty FullName
$argsFile = Join-Path $Build 'sources.txt'
($javaFiles | ForEach-Object { '"' + ($_ -replace '\\', '/') + '"' }) | Set-Content -LiteralPath $argsFile -Encoding ASCII
$classesDir = Join-Path $Build 'classes'
& $javac -encoding UTF-8 -source 8 -target 8 -Xlint:-options -bootclasspath "$AndroidJar;$LambdaStubs" -classpath "$AndroidJar;$ShizukuApi;$ShizukuProvider;$ShizukuAidl;$ShizukuShared;$AnnotationJar" -d $classesDir "@$argsFile"
if ($LASTEXITCODE -ne 0) { throw 'javac 失败' }

Write-Host '[3/6] d8 ...'
$classFiles = @()
$classFiles += Get-ChildItem -LiteralPath $classesDir -Recurse -Filter *.class | ForEach-Object { $_.FullName.Substring($Build.Length + 1) -replace '\\', '/' }
# Shizuku 的类不在 javac 输出目录里，需要一起交给 d8，否则 APK 里缺 rikka/moe 类会崩
$classFiles += @($ShizukuApi, $ShizukuProvider, $ShizukuAidl, $ShizukuShared, $AnnotationJar)
Push-Location $Build
try {
    & $java -Xmx1024m -cp $d8 com.android.tools.r8.D8 --release --min-api 25 --lib $AndroidJar --output (Join-Path $Build 'dex') @classFiles
    if ($LASTEXITCODE -ne 0) { throw 'd8 失败' }
} finally {
    Pop-Location
}
$dex = Join-Path $Build 'dex\classes.dex'
if (-not (Test-Path -LiteralPath $dex)) { throw '没有生成 classes.dex' }

Write-Host '[4/6] 打包 classes.dex ...'
$unsigned = Join-Path $Build 'unsigned.apk'
Copy-Item -LiteralPath $baseApk -Destination $unsigned -Force
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($unsigned, 'Update')
try {
    $old = $zip.GetEntry('classes.dex')
    if ($old) { $old.Delete() }
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $dex, 'classes.dex', [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
} finally {
    $zip.Dispose()
}

Write-Host '[5/6] zipalign + apksigner ...'
$aligned = Join-Path $Build 'aligned.apk'
& $zipalign -f -p 4 $unsigned $aligned
if ($LASTEXITCODE -ne 0) { throw 'zipalign 失败' }
$KsPass = $env:ADBFP_KEYSTORE_PASS
if (-not $KsPass) { throw '请先设置环境变量 ADBFP_KEYSTORE_PASS（签名密钥口令）' }
& $java -jar $apksigner sign --ks $Keystore --ks-key-alias tugou --ks-pass "pass:$KsPass" --key-pass "pass:$KsPass" --out $OutApk $aligned
if ($LASTEXITCODE -ne 0) { throw 'apksigner 失败' }

Write-Host '[6/6] 校验 ...'
& $java -jar $apksigner verify --verbose --print-certs $OutApk
if ($LASTEXITCODE -ne 0) { throw 'apksigner verify 失败' }
& $aapt2 dump badging $OutApk | Select-String -Pattern 'package:|sdkVersion|targetSdkVersion|application-label:' | ForEach-Object { $_.Line }

$hash = (Get-FileHash -LiteralPath $OutApk -Algorithm SHA256).Hash
$size = (Get-Item -LiteralPath $OutApk).Length
Write-Host ''
Write-Host "APK 输出：$OutApk"
Write-Host "大小：$size 字节"
Write-Host "SHA256：$hash"