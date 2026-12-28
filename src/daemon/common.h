#ifndef ANYTIME_COMMON_H
#define ANYTIME_COMMON_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>
#include <cstdint>

// Global runtime context (set once in main before threads start)
extern std::wstring g_rootDir;
extern std::wstring g_exeDir;
extern std::wstring g_logPath;
extern HANDLE g_wakeEvent;
extern std::atomic<bool> g_shutdownRequested;
extern std::atomic<bool> g_stopFtpRequested;
extern std::atomic<bool> g_startFtpRequested;
extern std::atomic<int> g_activeTransfers;
extern std::wstring g_pipeName;

struct Config {
    int port = 5555;
    bool portCustom = false;
    int ftpPort = 2121;
    std::string ftpUser = "anytime";
    std::string ftpPassword;
    bool passwordModeCustom = false;
    std::wstring deviceSerial;
    std::wstring deviceModel;
    std::wstring deviceName;
    std::wstring mount = L"P:";
    std::wstring root = L"/sdcard";
    bool manageAll = true;
    std::wstring manageList; // semicolon separated hardware serials when manageAll=false
    bool allowLanScan = true;
    int lanScanInterval = 180;
};

// Encoding / string helpers
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& w);
std::wstring AcpOrUtf8ToWide(const std::string& s);
std::wstring TrimW(const std::wstring& s);
std::string TrimA(const std::string& s);
std::wstring ToLowerW(std::wstring s);
std::wstring ToUpperW(std::wstring s);
std::string ToLowerA(std::string s);
std::string ToUpperA(std::string s);
std::string ToUpperA(std::string s);
bool IEqualsW(const std::wstring& a, const std::wstring& b);
bool IEqualsA(const std::string& a, const std::string& b);
bool StartsWithI(const std::wstring& s, const std::wstring& prefix);
bool ContainsI(const std::wstring& s, const std::wstring& needle);
std::vector<std::wstring> SplitW(const std::wstring& s, wchar_t sep);
std::vector<std::string> SplitLinesA(const std::string& s);
std::vector<std::wstring> SplitLinesW(const std::wstring& s);
std::wstring JoinPathW(const std::wstring& a, const std::wstring& b);
std::wstring QuoteArgW(const std::wstring& arg);

// File helpers (wide Win32)
bool FileExistsW(const std::wstring& path);
bool DirExistsW(const std::wstring& path);
bool ReadFileAllW(const std::wstring& path, std::string& out);
bool WriteFileAllW(const std::wstring& path, const std::string& data);
bool AppendFileAllW(const std::wstring& path, const std::string& data);
bool CopyFileOverwriteW(const std::wstring& src, const std::wstring& dst);
bool EnsureDirW(const std::wstring& path);
bool EnsureDirTreeW(const std::wstring& path);

// Time / logging
std::wstring NowLocalStampW();
std::wstring NowUtcFtpStampW();
void InitLogging(const std::wstring& rootDir);
void LogW(const std::wstring& msg);
void LogA(const std::string& msg);
void LogErrorW(const std::wstring& msg);

// Config
bool LoadConfigW(const std::wstring& path, Config& cfg);

// Process
struct CaptureResult {
    bool started = false;
    bool timedOut = false;
    DWORD exitCode = 0;
    std::string output;
};
CaptureResult RunCaptureW(const std::wstring& cmdLine, DWORD timeoutMs);
std::wstring FindProjectAdbPath();
std::wstring GetLocalIPv4String();
std::wstring GetLocalIpPrefix24();

// Network helpers
bool TcpOpenW(const std::wstring& host, int port, int timeoutMs);
bool TcpOpenA(const std::string& host, int port, int timeoutMs);
std::vector<std::string> ScanLanHosts(int port, int timeoutMs);

// Shell notification
void NotifyDriveChange(const std::wstring& driveRoot, bool added);

// Misc
std::wstring BashSafeKey(const std::wstring& s);
bool ValidIpv4A(const std::string& s);
bool ParseHostPortA(const std::string& s, std::string& host, int& port);

#endif