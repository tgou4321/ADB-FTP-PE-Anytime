#pragma once

#include <string>
#include <vector>

namespace AdbfpDiag {

struct Check {
    std::string name;    // 项目名（UTF-8）
    int level = 0;       // 0=正常, 1=提醒, 2=异常
    std::string detail;  // 中文结果/失败原因（UTF-8）
};

struct Report {
    std::vector<Check> checks;
    int ok = 0;
    int warn = 0;
    int fail = 0;
    std::string text;
};

struct ExportResult {
    bool ok = false;
    std::wstring zipPath;
    std::string message;
};

// 环境自检：WinFsp、虚拟盘驱动、防火墙规则、计划任务、端口占用。
Report RunEnvironmentChecks(const std::wstring& baseDir);

// 导出脱敏诊断包到 <baseDir>\diagnostics\ADB-FTP-PE-Anytime_诊断包_<时间>.zip。
ExportResult ExportDiagnosticPackage(const std::wstring& baseDir);

} // namespace AdbfpDiag
