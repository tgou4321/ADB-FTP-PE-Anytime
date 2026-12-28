param(
    [Parameter(Mandatory = $true)]
    [string]$BaseDir
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Say([string]$text) {
    Write-Output $text
    Write-Output ''
}

try {
    $base = (Resolve-Path -LiteralPath $BaseDir).Path
} catch {
    Say '找不到项目目录，无法备份喵~'
    exit 1
}

Set-Location -LiteralPath $env:TEMP
$backupDir = Join-Path (Split-Path $base -Parent) 'ADB-FTP PE Anytime_备份'
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$zipPath = Join-Path $backupDir ("ADB-FTP PE Anytime_备份_{0}.zip" -f $stamp)

Say '正在备份项目，请稍候（不会停止当前服务）喵~'

try {
    New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
} catch {
    Say ('无法创建备份目录：' + $_.Exception.Message + ' 喵~')
    exit 1
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

# 不打包：运行日志、挂载运行时副本、已发布的成品包（可重新生成）
$skipDirs = @('logs', 'data\drive_runtime', 'github发布\release附件', '.git', 'data\drive_runtime\tmp')
$zip = $null
$fileCount = 0
try {
    $zip = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    $stack = New-Object System.Collections.Stack
    $stack.Push($base)
    while ($stack.Count -gt 0) {
        $dir = [string]$stack.Pop()
        $items = @(Get-ChildItem -LiteralPath $dir -Force -ErrorAction SilentlyContinue)
        foreach ($it in $items) {
            if ($it.Attributes -band [System.IO.FileAttributes]::ReparsePoint) { continue }
            if ($it.PSIsContainer) {
                $relDir = $it.FullName.Substring($base.Length).TrimStart('\')
                if ($skipDirs -contains $relDir.ToLowerInvariant()) { continue }
                $stack.Push($it.FullName)
                continue
            }
            $rel = $it.FullName.Substring($base.Length).TrimStart('\') -replace '\\', '/'
            $entry = $zip.CreateEntry($rel, [System.IO.Compression.CompressionLevel]::Optimal)
            $in = $null
            $out = $null
            try {
                $in = [System.IO.File]::Open(
                    $it.FullName,
                    [System.IO.FileMode]::Open,
                    [System.IO.FileAccess]::Read,
                    ([System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete))
                $out = $entry.Open()
                $in.CopyTo($out)
            } finally {
                if ($out) { $out.Dispose() }
                if ($in) { $in.Dispose() }
            }
            $fileCount++
        }
    }
    $note = @(
        'ADB-FTP PE Anytime 一键备份 by土狗',
        ('备份时间：' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')),
        ('原项目目录：' + $base),
        '',
        '恢复方法：',
        '1. 本次备份不会停止服务，也不会修改或删除原项目文件。',
        '2. 需要恢复时，把本压缩包全部内容解压覆盖回原项目目录（目录名 ADB-FTP PE Anytime）。',
        '3. 如果原项目目录已被删除，解压后运行 0-一键使用.bat 或 4-重启服务.bat 即可恢复。',
        '',
        '说明：',
        '- config.ini、data、脚本、APK、Magisk 模块和源码都已包含在备份内。',
        '- 为控制体积，logs、data\drive_runtime、GitHub发布\Release附件 未打包（这些都可以重新生成）。',
        '- 电脑端电脑FTP共享空间里的盘符联接未打包（守护启动后会自动重建 C/D/E/G/I 盘共享入口）。',
        '- 本备份不会卸载 WinFsp 驱动，也不会清理手机里的 APK/模块。'
    ) -join "`r`n"
    $entry = $zip.CreateEntry('_备份说明.txt')
    $sw = New-Object System.IO.StreamWriter($entry.Open(), (New-Object System.Text.UTF8Encoding($false)))
    $sw.Write($note)
    $sw.Close()
    $zip.Dispose()
    $zip = $null
} catch {
    if ($zip) { try { $zip.Dispose() } catch { } }
    try {
        if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue }
    } catch { }
    Say ('备份失败：' + $_.Exception.Message + ' 喵~')
    Say '原项目文件未被修改，请检查磁盘空间或文件占用后重试喵~'
    exit 1
}

try {
    $zcheck = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    $entryCount = $zcheck.Entries.Count
    $zcheck.Dispose()
    if ($entryCount -lt 1) { throw '备份包为空' }
} catch {
    Say ('备份校验失败：' + $_.Exception.Message + ' 喵~')
    exit 1
}

# 只保留最近 5 份备份，避免越攒越多
$removedOld = 0
try {
    $oldZips = @(Get-ChildItem -LiteralPath $backupDir -Filter 'ADB-FTP PE Anytime_备份_*.zip' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -Skip 5)
    foreach ($o in $oldZips) {
        Remove-Item -LiteralPath $o.FullName -Force -ErrorAction SilentlyContinue
        $removedOld++
    }
} catch { }

$sizeMB = [math]::Round((Get-Item -LiteralPath $zipPath).Length / 1MB, 1)
Say ("备份完成，共 {0} 个文件，压缩包约 {1} MB 喵~" -f $fileCount, $sizeMB)
Say ("备份位置：{0}喵~" -f $zipPath)
Say '恢复方法：把备份包解压覆盖回原项目目录，然后运行 0-一键使用.bat 或 4-重启服务.bat 即可喵~'
if ($removedOld -gt 0) { Say ("已自动清理 {0} 个旧备份，最多保留最近 5 份喵~" -f $removedOld) }
Say '本次备份不会停止服务，也不会修改或删除原项目文件喵~'
exit 0