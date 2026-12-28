// ADB-FTP PE Anytime - 电脑端网页控制台
// 单文件 Win32 + Winsock 本地服务，监听 127.0.0.1，提供 /api/state 与 /api/action
// 编译：g++ -std=c++17 -O2 -s -mwindows -Wl,-e,mainCRTStartup main.cpp -o anytime_console.exe -lws2_32 -lshell32 -ldwmapi -lgdiplus -lcomdlg32
// 交叉编译（Linux 主机）：x86_64-w64-mingw32-g++ 同上，另加 -static

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <tlhelp32.h>

#include <string>
#include <vector>
#include <map>
#include <set>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <thread>
#include <mutex>
#include <cmath>
#include <cctype>
#include <cstring>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <dwmapi.h>

#include "web_asset.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comdlg32.lib")

static std::wstring g_base;      // 项目根目录
static std::string  g_token;     // 本次运行的随机口令
static std::atomic<bool> g_quit(false);
static HWND         g_hwnd = nullptr;
static bool         g_browserMode = false;
static ULONG_PTR    g_gdiplusToken = 0;
static bool         g_gdiplusReady = false;

// ---------------- 基础工具 ----------------
static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// 批处理/Windows PowerShell 重定向输出是 GBK(936)，统一转成 UTF-8 给页面
static std::string ToUtf8Auto(const std::string& s) {
    if (s.empty()) return s;
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), nullptr, 0);
    if (wn > 0) return s;  // 本身是合法 UTF-8
    int n = MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return s;
    std::wstring w(n, 0);
    MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), &w[0], n);
    return WideToUtf8(w);
}

static std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

static std::string ReadFileBytes(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(h);
        return std::string();
    }
    std::string data((size_t)size.QuadPart, 0);
    DWORD read = 0;
    if (!ReadFile(h, &data[0], (DWORD)data.size(), &read, nullptr)) { CloseHandle(h); return std::string(); }
    CloseHandle(h);
    data.resize(read);
    return data;
}

static bool WriteLogLine(const std::string& line) {
    std::wstring p = g_base + L"\\logs\\console.log";
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    SYSTEMTIME st; GetLocalTime(&st);
    char head[64];
    sprintf_s(head, "[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::string s = std::string(head) + line + "\r\n";
    DWORD wrote = 0;
    WriteFile(h, s.data(), (DWORD)s.size(), &wrote, nullptr);
    CloseHandle(h);
    return true;
}

static std::string NowText() {
    SYSTEMTIME st; GetLocalTime(&st);
    char b[32];
    sprintf_s(b, "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return std::string(b);
}

static std::string JsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; sprintf_s(b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o;
}

static std::map<std::string, std::string> ParseIni(const std::string& text) {
    std::map<std::string, std::string> m;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t p = line.find('=');
        if (p == std::string::npos) continue;
        std::string k = Trim(line.substr(0, p));
        std::string v = Trim(line.substr(p + 1));
        if (!k.empty()) m[k] = v;
    }
    return m;
}

static DWORD FindProcessPid(const std::wstring& exeName) {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (exeName == pe.szExeFile) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool PortOpen(int port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    DWORD tv = 300;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    bool ok = connect(s, (sockaddr*)&a, sizeof(a)) == 0;
    closesocket(s);
    return ok;
}

// 运行命令并收集输出（stdin 关闭 => 批处理里的 set /p 读到 EOF，走默认分支）
static std::string RunCmd(const std::wstring& cmdline, DWORD timeoutMs, int* exitCode, const std::wstring& cwd) {
    HANDLE outR = nullptr, outW = nullptr;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&outR, &outW, &sa, 0)) return std::string();
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outW;
    si.hStdError = outW;
    si.hStdInput = NULL;

    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                             nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(outW);
    if (!ok) { CloseHandle(outR); return std::string("无法启动命令"); }

    std::string out;
    DWORD start = GetTickCount();
    bool killed = false;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(outR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char buf[4096];
            DWORD got = 0;
            if (ReadFile(outR, buf, std::min<DWORD>(avail, (DWORD)sizeof(buf)), &got, nullptr) && got > 0) {
                out.append(buf, got);
                if (out.size() > 200000) out.erase(0, out.size() - 200000);
            }
        }
        DWORD wait = WaitForSingleObject(pi.hProcess, 30);
        if (wait == WAIT_OBJECT_0) {
            // 收尾：把剩余数据读完
            for (;;) {
                DWORD a2 = 0;
                if (!PeekNamedPipe(outR, nullptr, 0, nullptr, &a2, nullptr) || a2 == 0) break;
                char buf[4096];
                DWORD got = 0;
                if (!ReadFile(outR, buf, std::min<DWORD>(a2, (DWORD)sizeof(buf)), &got, nullptr) || got == 0) break;
                out.append(buf, got);
            }
            break;
        }
        if (GetTickCount() - start > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            killed = true;
            out += "\n[控制台] 命令超时，已终止";
            break;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = killed ? -1 : (int)code;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(outR);
    return ToUtf8Auto(out);
}

// 取末尾 N 行
static std::vector<std::string> TailLines(const std::string& text, size_t maxLines) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
    }
    if (lines.size() > maxLines) lines.erase(lines.begin(), lines.end() - maxLines);
    return lines;
}

// ---------------- 状态采集 ----------------
struct DeviceRow {
    std::string serial, drive, model, state, label;
};

static bool DriveRootPresent(const std::string& drive) {
    if (drive.size() < 2 || drive[1] != ':') return false;
    wchar_t root[4] = {(wchar_t)drive[0], L':', L'\\', 0};
    UINT type = GetDriveTypeW(root);
    return type != DRIVE_NO_ROOT_DIR && type != DRIVE_UNKNOWN;
}

static std::string DriveVolumeLabel(const std::string& drive) {
    if (!DriveRootPresent(drive)) return std::string();
    wchar_t root[4] = {(wchar_t)drive[0], L':', L'\\', 0};
    wchar_t name[MAX_PATH + 1] = {0};
    DWORD serial = 0, maxLen = 0, flags = 0;
    if (GetVolumeInformationW(root, name, MAX_PATH, &serial, &maxLen, &flags, nullptr, 0))
        return WideToUtf8(name);
    return std::string();
}

static std::map<std::string, std::string> ReadConfig() {
    return ParseIni(ReadFileBytes(g_base + L"\\config.ini"));
}

static std::vector<std::string> ListAdbDevices() {
    std::vector<std::string> result;
    std::wstring adb = g_base + L"\\tools\\platform-tools\\adb.exe";
    int code = 0;
    std::string out = RunCmd(L"\"" + adb + L"\" devices", 4000, &code, g_base);
    for (auto& l : TailLines(out, 100)) {
        std::string line = Trim(l);
        size_t tab = line.find('\t');
        if (tab == std::string::npos || line.substr(tab + 1) != "device") continue;
        std::string serial = Trim(line.substr(0, tab));
        if (!serial.empty()) result.push_back(serial);
    }
    return result;
}

static std::mutex g_adbCacheMutex;
static std::vector<std::string> g_adbCache;
static ULONGLONG g_adbCacheAt = 0;
static std::atomic<bool> g_adbRefreshRunning(false);

static void RefreshAdbCacheAsync() {
    if (g_adbRefreshRunning.exchange(true)) return;
    std::thread([] {
        std::vector<std::string> devices = ListAdbDevices();
        {
            std::lock_guard<std::mutex> lk(g_adbCacheMutex);
            g_adbCache = std::move(devices);
            g_adbCacheAt = GetTickCount64();
        }
        g_adbRefreshRunning.store(false);
    }).detach();
}

static std::vector<std::string> AdbDevicesCached() {
    std::vector<std::string> result;
    bool stale = false;
    {
        std::lock_guard<std::mutex> lk(g_adbCacheMutex);
        result = g_adbCache;
        stale = (g_adbCacheAt == 0 || GetTickCount64() - g_adbCacheAt > 5000);
    }
    if (stale) RefreshAdbCacheAsync();
    return result;
}

static int AdbOnlineCached() {
    return (int)AdbDevicesCached().size();
}

static std::string BuildStateJson() {
    auto cfg = ReadConfig();
    auto info = ParseIni(ReadFileBytes(g_base + L"\\data\\ftp_info.txt"));

    int adbPort = 5555;
    if (cfg.count("PORT")) adbPort = atoi(cfg["PORT"].c_str());
    int ftpPort = 2121;
    if (cfg.count("FTP_PORT")) ftpPort = atoi(cfg["FTP_PORT"].c_str());
    std::string user = cfg.count("FTP_USER") ? cfg["FTP_USER"] : "anytime";
    std::string pass = cfg.count("FTP_PASSWORD") ? cfg["FTP_PASSWORD"] : "";
    std::string ip = info.count("IP") ? info["IP"] : "";
    std::string started = info.count("STARTED") ? info["STARTED"] : "";

    DWORD pid = FindProcessPid(L"anytime_daemon.exe");
    bool ftpOpen = PortOpen(ftpPort);

    // 挂载记录
    std::vector<DeviceRow> rows;
    {
        std::string text = ReadFileBytes(g_base + L"\\data\\mounts_status.txt");
        for (auto& line : TailLines(text, 200)) {
            if (line.empty()) continue;
            std::vector<std::string> parts;
            size_t p = 0;
            while (p <= line.size()) {
                size_t q = line.find('|', p);
                if (q == std::string::npos) { parts.push_back(line.substr(p)); break; }
                parts.push_back(line.substr(p, q - p));
                p = q + 1;
            }
            if (parts.size() < 4) continue;
            if (parts[0].empty() || parts[1].size() < 2 || parts[1][1] != ':') continue;
            rows.push_back({parts[0], parts[1], parts[2], parts[3]});
        }
    }
    if (!pid) {
        rows.clear();
    } else {
        for (auto& d : rows) {
            if (d.state == "mounted" && !DriveRootPresent(d.drive)) d.state = "offline";
            d.label = DriveVolumeLabel(d.drive);
        }
    }

    // 在线设备（缓存 8 秒，避免频繁起 adb）
    int online = AdbOnlineCached();

    // 日志尾巴
    std::string logText = ReadFileBytes(g_base + L"\\logs\\daemon.log");
    if (logText.size() > 16000) logText.erase(0, logText.size() - 16000);
    auto logs = TailLines(logText, 40);

    std::ostringstream j;
    j << "{";
    j << "\"ok\":true,";
    j << "\"time\":\"" << JsonEscape(NowText()) << "\",";
    j << "\"daemon\":{\"running\":" << (pid ? "true" : "false") << ",\"pid\":" << (unsigned)pid << "},";
    j << "\"ftp\":{\"open\":" << (ftpOpen ? "true" : "false") << ",\"port\":" << ftpPort << "},";
    j << "\"adbPort\":" << adbPort << ",";
    j << "\"ip\":\"" << JsonEscape(ip) << "\",";
    j << "\"user\":\"" << JsonEscape(user) << "\",";
    j << "\"pass\":\"" << JsonEscape(pass) << "\",";
    j << "\"started\":\"" << JsonEscape(started) << "\",";
    j << "\"mount\":\"" << JsonEscape(cfg.count("MOUNT") ? cfg["MOUNT"] : "") << "\",";
    j << "\"root\":\"" << JsonEscape(cfg.count("ROOT") ? cfg["ROOT"] : "") << "\",";
    j << "\"online\":" << online << ",";
    j << "\"devices\":[";
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i) j << ",";
        j << "{\"serial\":\"" << JsonEscape(rows[i].serial) << "\","
          << "\"drive\":\"" << JsonEscape(rows[i].drive) << "\","
          << "\"model\":\"" << JsonEscape(rows[i].model) << "\","
          << "\"label\":\"" << JsonEscape(rows[i].label) << "\","
          << "\"state\":\"" << JsonEscape(rows[i].state) << "\"}";
    }
    j << "],";
    j << "\"logs\":[";
    for (size_t i = 0; i < logs.size(); ++i) {
        if (i) j << ",";
        j << "\"" << JsonEscape(logs[i]) << "\"";
    }
    j << "]}";
    return j.str();
}

// ---------------- 原生界面用的状态 ----------------
struct UiState {
    bool daemon = false;
    DWORD pid = 0;
    bool ftp = false;
    int ftpPort = 2121;
    int adbPort = 5555;
    int online = 0;
    std::string ip, user, pass, started, mount, root;
    std::string renamePhase, renameDrive, renameName;
    std::vector<DeviceRow> devices;
    std::vector<std::string> adbSerials;
    std::vector<std::string> logs;
};

static UiState CollectState() {
    UiState st;
    auto cfg = ReadConfig();
    auto info = ParseIni(ReadFileBytes(g_base + L"\\data\\ftp_info.txt"));

    if (cfg.count("PORT")) st.adbPort = atoi(cfg["PORT"].c_str());
    if (cfg.count("FTP_PORT")) st.ftpPort = atoi(cfg["FTP_PORT"].c_str());
    st.user = cfg.count("FTP_USER") ? cfg["FTP_USER"] : "anytime";
    st.pass = cfg.count("FTP_PASSWORD") ? cfg["FTP_PASSWORD"] : "";
    st.ip = info.count("IP") ? info["IP"] : "";
    st.started = info.count("STARTED") ? info["STARTED"] : "";
    st.mount = cfg.count("MOUNT") ? cfg["MOUNT"] : "";
    st.root = cfg.count("ROOT") ? cfg["ROOT"] : "";

    st.pid = FindProcessPid(L"anytime_daemon.exe");
    st.daemon = st.pid != 0;
    st.ftp = PortOpen(st.ftpPort);
    st.adbSerials = AdbDevicesCached();
    st.online = (int)st.adbSerials.size();

    std::string text = ReadFileBytes(g_base + L"\\data\\mounts_status.txt");
    for (auto& line : TailLines(text, 200)) {
        if (line.empty()) continue;
        std::vector<std::string> parts;
        size_t p = 0;
        while (p <= line.size()) {
            size_t q = line.find('|', p);
            if (q == std::string::npos) { parts.push_back(line.substr(p)); break; }
            parts.push_back(line.substr(p, q - p));
            p = q + 1;
        }
        if (parts.size() < 4) continue;
        if (parts[0].empty() || parts[1].size() < 2 || parts[1][1] != ':') continue;
        st.devices.push_back({parts[0], parts[1], parts[2], parts[3]});
    }
    if (!st.daemon) {
        st.devices.clear();
    } else {
        for (auto& d : st.devices) {
            if (d.state == "mounted" && !DriveRootPresent(d.drive)) d.state = "offline";
            d.label = DriveVolumeLabel(d.drive);
        }
    }

    std::string renameText = ReadFileBytes(g_base + L"\\data\\rename_state.txt");
    for (auto& line : TailLines(renameText, 2)) {
        if (line.empty()) continue;
        std::vector<std::string> parts;
        size_t p = 0;
        while (p <= line.size()) {
            size_t q = line.find('|', p);
            if (q == std::string::npos) { parts.push_back(line.substr(p)); break; }
            parts.push_back(line.substr(p, q - p));
            p = q + 1;
        }
        if (parts.size() >= 3) {
            st.renamePhase = parts[0];
            st.renameDrive = parts[1];
            st.renameName = parts[2];
            break;
        }
    }

    std::string logText = ReadFileBytes(g_base + L"\\logs\\daemon.log");
    if (logText.size() > 16000) logText.erase(0, logText.size() - 16000);
    st.logs = TailLines(logText, 6);
    return st;
}

// ---------------- 电脑档案握手 / 同步 ----------------
struct PcProfile {
    std::string id, name, ip, port, user, pass, adbPort, text;
};

enum class ProfileSyncResult { Synced, Skipped, Failed };

// 多台设备同时上线时，串行化临时文件与 adb 推送，避免互相覆盖
static std::mutex g_profileSyncMutex;

static bool ValidPcId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id) {
        if (!std::isalnum(c) && c != '.' && c != '_' && c != '-') return false;
    }
    return true;
}

static bool WriteUtf8File(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &wrote, nullptr);
    CloseHandle(h);
    return ok && wrote == data.size();
}

static bool BuildPcProfile(PcProfile& p) {
    auto idIni = ParseIni(ReadFileBytes(g_base + L"\\data\\pc_id.ini"));
    auto cfg = ReadConfig();
    auto info = ParseIni(ReadFileBytes(g_base + L"\\data\\ftp_info.txt"));

    p.id = idIni.count("PC_ID") ? Trim(idIni["PC_ID"]) : "";
    if (!ValidPcId(p.id)) return false;
    p.name = idIni.count("PC_NAME") ? Trim(idIni["PC_NAME"]) : "";
    if (p.name.empty()) p.name = "电脑";
    p.ip = info.count("IP") ? Trim(info["IP"]) : "";
    if (p.ip.empty()) return false;
    p.port = info.count("FTP_PORT") ? Trim(info["FTP_PORT"]) : "";
    if (p.port.empty() && cfg.count("FTP_PORT")) p.port = Trim(cfg["FTP_PORT"]);
    if (p.port.empty()) p.port = "2121";
    p.user = info.count("FTP_USER") ? Trim(info["FTP_USER"]) : "";
    if (p.user.empty() && cfg.count("FTP_USER")) p.user = Trim(cfg["FTP_USER"]);
    p.pass = cfg.count("FTP_PASSWORD") ? cfg["FTP_PASSWORD"] : "";
    p.adbPort = cfg.count("PORT") ? Trim(cfg["PORT"]) : "5555";
    if (p.adbPort.empty()) p.adbPort = "5555";

    p.text = "PC_ID=" + p.id + "\r\n"
           + "PC_NAME=" + p.name + "\r\n"
           + "PC_IP=" + p.ip + "\r\n"
           + "FTP_PORT=" + p.port + "\r\n"
           + "FTP_USER=" + p.user + "\r\n"
           + "FTP_PASSWORD=" + p.pass + "\r\n"
           + "ADB_PORT=" + p.adbPort + "\r\n"
           + "UPDATED=" + NowText() + "\r\n";
    return true;
}

static bool RemoteIniExists(const std::string& serial, const std::string& remotePath) {
    std::wstring adb = g_base + L"\\tools\\platform-tools\\adb.exe";
    std::wstring cmd = L"\"" + adb + L"\" -s " + Utf8ToWide(serial)
                     + L" shell \"su -c 'test -s " + Utf8ToWide(remotePath) + L" && echo YES'\"";
    int code = 0;
    std::string out = RunCmd(cmd, 6000, &code, g_base);
    return out.find("YES") != std::string::npos;
}

static ProfileSyncResult SyncProfileToDevice(const std::string& serial, bool overwrite, std::string* detail) {
    std::lock_guard<std::mutex> lk(g_profileSyncMutex);
    PcProfile p;
    if (!BuildPcProfile(p)) {
        if (detail) *detail = "缺少 data\\pc_id.ini 或电脑 IP";
        return ProfileSyncResult::Failed;
    }

    std::string remoteIni = "/data/adb/adbfp_pe_anytime/pcs/" + p.id + ".ini";
    if (!overwrite && RemoteIniExists(serial, remoteIni)) {
        if (detail) *detail = "已存在";
        return ProfileSyncResult::Skipped;
    }

    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring tmp = std::wstring(tmpDir) + L"adbfp_pc_" + Utf8ToWide(p.id) + L".ini";
    if (!WriteUtf8File(tmp, p.text)) {
        if (detail) *detail = "临时文件写入失败";
        return ProfileSyncResult::Failed;
    }

    std::wstring adb = g_base + L"\\tools\\platform-tools\\adb.exe";
    std::wstring serialW = Utf8ToWide(serial);
    std::wstring remoteTmp = L"/data/local/tmp/adbfp_pc_" + Utf8ToWide(p.id) + L".ini";
    int code = 0;
    std::wstring pushCmd = L"\"" + adb + L"\" -s " + serialW + L" push \"" + tmp + L"\" " + remoteTmp;
    RunCmd(pushCmd, 10000, &code, g_base);
    if (code != 0) {
        DeleteFileW(tmp.c_str());
        if (detail) *detail = "adb push 失败";
        return ProfileSyncResult::Failed;
    }

    std::wstring idW = Utf8ToWide(p.id);
    std::wstring sh = L"su -c 'umask 077; mkdir -p /data/adb/adbfp_pe_anytime/pcs; "
        L"chown root:root /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; "
        L"chmod 700 /data/adb/adbfp_pe_anytime /data/adb/adbfp_pe_anytime/pcs; "
        L"cp " + remoteTmp + L" /data/adb/adbfp_pe_anytime/pcs/" + idW + L".ini.tmp; "
        L"chmod 600 /data/adb/adbfp_pe_anytime/pcs/" + idW + L".ini.tmp; "
        L"mv -f /data/adb/adbfp_pe_anytime/pcs/" + idW + L".ini.tmp /data/adb/adbfp_pe_anytime/pcs/" + idW + L".ini; "
        L"if [ ! -f /data/adb/adbfp_pe_anytime/selected_pc ]; then echo " + idW + L" > /data/adb/adbfp_pe_anytime/selected_pc; chmod 600 /data/adb/adbfp_pe_anytime/selected_pc; fi; "
        L"cp /data/adb/adbfp_pe_anytime/pcs/" + idW + L".ini /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; "
        L"chmod 600 /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; "
        L"rm -f " + remoteTmp + L"'";
    std::wstring shCmd = L"\"" + adb + L"\" -s " + serialW + L" shell \"" + sh + L"\"";
    RunCmd(shCmd, 12000, &code, g_base);
    DeleteFileW(tmp.c_str());
    if (code != 0) {
        if (detail) *detail = "写入手机失败";
        return ProfileSyncResult::Failed;
    }
    if (detail) *detail = "已同步";
    return ProfileSyncResult::Synced;
}

static std::string SyncAllProfiles(bool overwrite) {
    PcProfile p;
    if (!BuildPcProfile(p)) return "缺少 data\\pc_id.ini 或电脑 IP，先运行一次 4-重启服务.bat";
    auto serials = ListAdbDevices();
    if (serials.empty()) return "没有在线设备，插上手机后再刷新";
    int synced = 0, skipped = 0, failed = 0;
    for (auto& s : serials) {
        std::string detail;
        auto r = SyncProfileToDevice(s, overwrite, &detail);
        if (r == ProfileSyncResult::Synced) synced++;
        else if (r == ProfileSyncResult::Skipped) skipped++;
        else failed++;
    }
    std::string msg = "已同步 " + std::to_string(synced) + " 台";
    if (skipped) msg += "，已存在 " + std::to_string(skipped) + " 台";
    if (failed) msg += "，失败 " + std::to_string(failed) + " 台";
    return msg;
}

// ---------------- HTTP ----------------
static void SendAll(SOCKET s, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        int n = send(s, data.data() + sent, (int)(data.size() - sent), 0);
        if (n <= 0) break;
        sent += n;
    }
}

static void Respond(SOCKET s, int code, const std::string& type, const std::string& body) {
    const char* reason = "OK";
    if (code == 400) reason = "Bad Request";
    else if (code == 403) reason = "Forbidden";
    else if (code == 404) reason = "Not Found";
    else if (code == 405) reason = "Method Not Allowed";
    else if (code == 500) reason = "Internal Server Error";
    std::ostringstream h;
    h << "HTTP/1.1 " << code << " " << reason << "\r\n";
    h << "Content-Type: " << type << "\r\n";
    h << "Content-Length: " << body.size() << "\r\n";
    h << "Cache-Control: no-store\r\n";
    h << "Connection: close\r\n\r\n";
    SendAll(s, h.str() + body);
}

static std::string Lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static std::string HeaderValue(const std::string& headers, const std::string& name) {
    std::string key = Lower(name) + ":";
    std::istringstream in(headers);
    std::string line;
    while (std::getline(in, line)) {
        std::string l = Lower(line);
        if (l.rfind(key, 0) == 0) {
            std::string v = line.substr(key.size());
            return Trim(v);
        }
    }
    return std::string();
}

static std::string ServePage() {
    // 优先用外部网页（方便改样式，不用重编译）；找不到就用内嵌进 exe 的那份
    std::string html = ReadFileBytes(g_base + L"\\网页控制台\\index.html");
    if (html.empty()) {
        html.assign(reinterpret_cast<const char*>(kIndexHtml), kIndexHtmlLen);
    }
    if (html.empty()) {
        return std::string("<html><meta charset=\"utf-8\"><body style=\"background:#0b0f10;color:#eee;font-family:sans-serif\">"
                           "<h3>页面资源缺失</h3><p>exe 内嵌页面异常，请重新编译。</p></body></html>");
    }
    size_t pos;
    while ((pos = html.find("__TOKEN__")) != std::string::npos) {
        html.replace(pos, 9, g_token);
    }
    return html;
}

static std::string RunAction(const std::string& name, int* code) {
    *code = 0;
    auto runBat = [&](const std::wstring& bat, DWORD timeout) -> std::string {
        std::wstring cmd = L"cmd.exe /c \"\"" + g_base + L"\\" + bat + L"\" --no-pause\"";
        return RunCmd(cmd, timeout, code, g_base);
    };
    // 初始化、卸载、一键使用会等待用户输入，必须开可见的控制台窗口
    auto runBatWindow = [&](const std::wstring& bat) -> std::string {
        std::wstring params = L"/c \"\"" + g_base + L"\\" + bat + L"\"\"";
        HINSTANCE r = ShellExecuteW(nullptr, L"open", L"cmd.exe", params.c_str(), g_base.c_str(), SW_SHOWNORMAL);
        if ((INT_PTR)r <= 32) {
            *code = 1;
            return std::string("无法打开脚本窗口");
        }
        return std::string("已打开脚本窗口，请按提示操作");
    };
    if (name == "one_click") return runBatWindow(L"0-一键使用.bat");
    if (name == "init_config") return runBatWindow(L"1-初始化配置.bat");
    if (name == "stop_all") return runBat(L"9-停止全部.bat", 60000);
    if (name == "uninstall") return runBatWindow(L"8-一键卸载.bat");
    if (name == "restart") return runBat(L"4-重启服务.bat", 120000);
    if (name == "start_ftp") return runBat(L"2-启动电脑FTP.bat", 90000);
    if (name == "stop_ftp") return runBat(L"3-停止电脑FTP.bat", 60000);
    if (name == "backup") return runBat(L"7-一键备份.bat", 180000);
    if (name == "sync_pc") {
        std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \""
                           + g_base + L"\\scripts\\refresh_ftp_info.ps1\" -BaseDir \"" + g_base + L"\"";
        RunCmd(cmd, 30000, code, g_base);
        return SyncAllProfiles(false);
    }
    if (name == "refresh_ip") {
        std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \""
                           + g_base + L"\\scripts\\refresh_ftp_info.ps1\" -BaseDir \"" + g_base + L"\"";
        return RunCmd(cmd, 30000, code, g_base);
    }
    if (name == "open_shared") {
        ShellExecuteW(nullptr, L"open", (g_base + L"\\电脑端\\电脑FTP共享空间").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return std::string("已打开共享目录");
    }
    if (name == "open_logs") {
        ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + g_base + L"\\logs\\daemon.log\"").c_str(), nullptr, SW_SHOWNORMAL);
        return std::string("已打开日志");
    }
    if (name == "quit") {
        g_quit = true;
        if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        return std::string("控制台已退出");
    }
    *code = 404;
    return std::string("未知操作");
}

static void HandleClient(SOCKET s) {
    DWORD tv = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    std::string req;
    char buf[4096];
    while (req.size() < 65536) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, n);
        if (req.find("\r\n\r\n") != std::string::npos) break;
    }
    if (req.empty()) { closesocket(s); return; }

    size_t headEnd = req.find("\r\n\r\n");
    std::string head = (headEnd == std::string::npos) ? req : req.substr(0, headEnd);
    std::string body = (headEnd == std::string::npos) ? std::string() : req.substr(headEnd + 4);

    std::istringstream hs(head);
    std::string reqLine;
    std::getline(hs, reqLine);
    if (!reqLine.empty() && reqLine.back() == '\r') reqLine.pop_back();

    std::istringstream rl(reqLine);
    std::string method, target, version;
    rl >> method >> target >> version;
    if (method.empty() || target.empty()) { Respond(s, 400, "text/plain; charset=utf-8", "bad request"); closesocket(s); return; }

    std::string path = target;
    size_t q = path.find('?');
    if (q != std::string::npos) path = path.substr(0, q);

    // 只接受本机 Host，防 DNS rebinding
    std::string host = HeaderValue(head, "Host");
    if (!(host.rfind("127.0.0.1", 0) == 0 || host.rfind("localhost", 0) == 0)) {
        Respond(s, 403, "text/plain; charset=utf-8", "forbidden");
        closesocket(s);
        return;
    }

    if (method == "GET" && (path == "/" || path == "/index.html")) {
        Respond(s, 200, "text/html; charset=utf-8", ServePage());
        closesocket(s);
        return;
    }
    if (method == "GET" && path == "/api/state") {
        Respond(s, 200, "application/json; charset=utf-8", BuildStateJson());
        closesocket(s);
        return;
    }
    if (method == "POST" && path == "/api/action") {
        // 必须带正确口令 + 同源头，防 CSRF
        std::string token = HeaderValue(head, "X-Token");
        if (token != g_token) {
            Respond(s, 403, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"bad token\"}");
            closesocket(s);
            return;
        }
        std::string origin = HeaderValue(head, "Origin");
        if (!origin.empty()) {
            std::string o = Lower(origin);
            if (o.find("127.0.0.1") == std::string::npos && o.find("localhost") == std::string::npos) {
                Respond(s, 403, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"bad origin\"}");
                closesocket(s);
                return;
            }
        }
        std::string name;
        size_t p = body.find("name=");
        if (p != std::string::npos) {
            name = body.substr(p + 5);
            size_t amp = name.find('&');
            if (amp != std::string::npos) name = name.substr(0, amp);
        }
        int code = 0;
        std::string out = RunAction(name, &code);
        WriteLogLine("action=" + name + " exit=" + std::to_string(code));
        std::ostringstream j;
        j << "{\"ok\":" << (code == 0 ? "true" : "false") << ",\"exit\":" << code
          << ",\"output\":\"" << JsonEscape(out) << "\"}";
        Respond(s, 200, "application/json; charset=utf-8", j.str());
        closesocket(s);
        return;
    }
    Respond(s, 404, "text/plain; charset=utf-8", "not found");
    closesocket(s);
}

static std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    return std::wstring(buf, n);
}

static std::wstring ParentDir(std::wstring p) {
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? p : p.substr(0, pos);
}

static void EnsureDir(const std::wstring& p) {
    std::wstring cur;
    for (size_t i = 0; i < p.size(); ++i) {
        cur += p[i];
        if ((p[i] == L'\\' || p[i] == L'/') && cur.size() > 3) CreateDirectoryW(cur.c_str(), nullptr);
    }
    CreateDirectoryW(p.c_str(), nullptr);
}

static std::string MakeToken() {
    static const char* hex = "0123456789abcdef";
    std::string s;
    srand(GetTickCount() ^ (unsigned)GetCurrentProcessId());
    for (int i = 0; i < 24; ++i) s += hex[rand() % 16];
    return s;
}

// ---------------- 原生 Win32 界面（不依赖浏览器） ----------------
static void ServerLoop(SOCKET srv) {
    while (!g_quit) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(srv, &fds);
        timeval tv{0, 500000};
        int r = select(0, &fds, nullptr, nullptr, &tv);
        if (r > 0 && FD_ISSET(srv, &fds)) {
            SOCKET c = accept(srv, nullptr, nullptr);
            if (c != INVALID_SOCKET) HandleClient(c);
        }
    }
}

static const int UI_W = 1160, UI_H = 920;
static COLORREF C_BG      = RGB(10, 14, 15);
static COLORREF C_PANEL   = RGB(17, 23, 25);
static COLORREF C_PANEL2  = RGB(14, 20, 22);
static COLORREF C_BORDER  = RGB(30, 42, 46);
static COLORREF C_TEXT    = RGB(230, 239, 234);
static COLORREF C_LABEL_STRONG = RGB(236, 246, 240);
static COLORREF C_DIM     = RGB(143, 163, 156);
static COLORREF C_GREEN   = RGB(53, 224, 143);
static COLORREF C_GREENBG = RGB(18, 53, 42);
static COLORREF C_RED     = RGB(255, 107, 107);
static COLORREF C_REDBG   = RGB(53, 24, 24);
static COLORREF C_AMBER   = RGB(255, 184, 77);
static COLORREF C_AMBERBG = RGB(48, 38, 20);
static COLORREF C_BTN_PRESS = RGB(26, 36, 33);
static COLORREF C_PRIMARY_PRESS = RGB(38, 180, 113);
static COLORREF C_PRIMARY_TEXT = RGB(6, 24, 16);
static COLORREF C_TERM_BG     = RGB(3, 10, 7);
static COLORREF C_TERM_BORDER = RGB(31, 92, 62);
static COLORREF C_TERM_GREEN  = RGB(126, 255, 158);
static COLORREF C_TERM_DIM    = RGB(76, 163, 102);
static bool g_lightMode = false;
static int g_glassPercent = 68;
static bool g_wallpaperEnabled = true;
static std::wstring g_wallpaperPath;
static Gdiplus::Bitmap* g_bgBitmap = nullptr;
static int g_bgW = 0, g_bgH = 0;
static bool g_appearanceOpen = false;
static RECT g_appearanceRect{0, 0, 0, 0};
static RECT g_glassSliderRect{0, 0, 0, 0};
static RECT g_glassSliderThumbRect{0, 0, 0, 0};
static RECT g_wallpaperSwitchRect{0, 0, 0, 0};
static bool g_glassSliderDragging = false;

static void ApplyTheme() {
    if (g_lightMode) {
        C_BG      = RGB(202, 213, 207);
        C_PANEL   = RGB(216, 226, 220);
        C_PANEL2  = RGB(196, 209, 202);
        C_BORDER  = RGB(162, 179, 170);
        C_TEXT    = RGB(21, 32, 27);
        C_LABEL_STRONG = RGB(0, 0, 0);
        C_DIM     = RGB(72, 88, 81);
        C_GREEN   = RGB(9, 108, 74);
        C_GREENBG = RGB(204, 231, 219);
        C_RED     = RGB(178, 54, 54);
        C_REDBG   = RGB(238, 219, 219);
        C_AMBER   = RGB(160, 104, 24);
        C_AMBERBG = RGB(235, 224, 201);
        C_BTN_PRESS = RGB(184, 201, 192);
        C_PRIMARY_PRESS = RGB(8, 95, 65);
        C_PRIMARY_TEXT = RGB(255, 255, 255);
    } else {
        C_BG      = RGB(10, 14, 15);
        C_PANEL   = RGB(17, 23, 25);
        C_PANEL2  = RGB(14, 20, 22);
        C_BORDER  = RGB(30, 42, 46);
        C_TEXT    = RGB(230, 239, 234);
        C_LABEL_STRONG = RGB(236, 246, 240);
        C_DIM     = RGB(143, 163, 156);
        C_GREEN   = RGB(53, 224, 143);
        C_GREENBG = RGB(18, 53, 42);
        C_RED     = RGB(255, 107, 107);
        C_REDBG   = RGB(53, 24, 24);
        C_AMBER   = RGB(255, 184, 77);
        C_AMBERBG = RGB(48, 38, 20);
        C_BTN_PRESS = RGB(26, 36, 33);
        C_PRIMARY_PRESS = RGB(38, 180, 113);
        C_PRIMARY_TEXT = RGB(6, 24, 16);
    }
}

static void LoadTheme() {
    std::string t = Trim(ReadFileBytes(g_base + L"\\data\\console_theme.txt"));
    g_lightMode = (t == "light");
    ApplyTheme();
}

static void SaveTheme() {
    const char* s = g_lightMode ? "light" : "dark";
    HANDLE hf = CreateFileW((g_base + L"\\data\\console_theme.txt").c_str(), GENERIC_WRITE,
                            FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(hf, s, (DWORD)strlen(s), &w, nullptr);
        CloseHandle(hf);
    }
}

static double g_scale = 1.0;
static UiState g_state;
static bool g_showPass = true;
static std::mutex g_uiMutex;
static std::string g_busy;
static std::wstring g_toast;
static DWORD g_toastAt = 0;
static HFONT g_fH1 = nullptr, g_fSub = nullptr, g_fLabel = nullptr, g_fLabelStrong = nullptr, g_fValue = nullptr;
static HFONT g_fCardSub = nullptr, g_fSection = nullptr, g_fBody = nullptr, g_fBtn = nullptr, g_fMono = nullptr, g_fTerminal = nullptr;

struct UiHit { int id; RECT r; };
static std::vector<UiHit> g_hits;
static int g_hoverId = 0;
static int g_pressedId = 0;

// 设备表“盘符 + 卷标”就地改名
struct DriveNameHit { RECT r; int index; };
static std::vector<DriveNameHit> g_driveNameHits;
static std::map<std::string, std::string> g_driveNames;
static HWND g_nameEdit = nullptr;
static WNDPROC g_nameEditOldProc = nullptr;
static int g_nameEditRow = -1;
static std::string g_nameEditSerial;
static RECT g_nameEditFrame{};
static HBRUSH g_editBrush = nullptr;
static bool g_editBrushLight = false;

static int UiPx(int v) { return (int)std::lround(v * g_scale); }

static std::string LowerKey(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static void LoadDriveNames() {
    g_driveNames.clear();
    auto m = ParseIni(ReadFileBytes(g_base + L"\\data\\drive_names.ini"));
    for (auto& kv : m) {
        if (!kv.first.empty() && !kv.second.empty())
            g_driveNames[LowerKey(kv.first)] = kv.second;
    }
}

static void SaveDriveNames() {
    std::string out = "# ADB-FTP PE Anytime drive display names\r\n# serial=name\r\n";
    for (auto& kv : g_driveNames) {
        if (!kv.second.empty()) out += kv.first + "=" + kv.second + "\r\n";
    }
    HANDLE h = CreateFileW((g_base + L"\\data\\drive_names.ini").c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(h, out.data(), (DWORD)out.size(), &wrote, nullptr);
    CloseHandle(h);
}

static std::string DriveDisplayName(const DeviceRow& d) {
    auto it = g_driveNames.find(LowerKey(d.serial));
    if (it != g_driveNames.end() && !it->second.empty()) return it->second;
    if (!d.label.empty()) return d.label;
    return d.model;
}

static std::wstring DriveCellText(const DeviceRow& d) {
    std::wstring s = Utf8ToWide(d.drive);
    std::string n = DriveDisplayName(d);
    if (!n.empty()) s += L"  " + Utf8ToWide(n);
    return s;
}

static COLORREF EditFillColor() {
    return g_lightMode ? RGB(222, 231, 225) : RGB(24, 30, 32);
}

static COLORREF EditBorderColor() {
    return g_lightMode ? RGB(146, 170, 158) : RGB(74, 94, 87);
}

static bool UpdateMountLetter(const std::string& serial, const std::string& letter) {
    std::wstring path = g_base + L"\\data\\mounts.ini";
    std::string text = ReadFileBytes(path);
    std::string key = LowerKey(serial);
    std::string out = "# ADB-FTP PE Anytime device drive mapping by TuGou\r\n# key=drive\r\n";
    bool replaced = false;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = Trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') {
            out += line + "\r\n";
            continue;
        }
        size_t p = line.find('=');
        if (p == std::string::npos) {
            out += line + "\r\n";
            continue;
        }
        std::string k = Trim(line.substr(0, p));
        if (LowerKey(k) == key) {
            out += serial + "=" + letter + "\r\n";
            replaced = true;
        } else {
            out += line + "\r\n";
        }
    }
    if (!replaced) out += serial + "=" + letter + "\r\n";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    WriteFile(h, out.data(), (DWORD)out.size(), &wrote, nullptr);
    CloseHandle(h);
    return true;
}

static bool TryRenameVolume(const std::string& drive, const std::string& name) {
    if (drive.size() < 2 || drive[1] != ':' || name.empty()) return false;
    wchar_t root[4] = {(wchar_t)drive[0], L':', L'\\', 0};
    return SetVolumeLabelW(root, Utf8ToWide(name).c_str()) != FALSE;
}

static int g_scrollY = 0;
static bool g_scrollDragging = false;
static int g_scrollDragStartY = 0;
static int g_scrollDragStartPos = 0;
static RECT g_scrollTrackRect{};
static RECT g_scrollThumbRect{};

// 底部终端：高度可拖、内容可单独滚动
static int g_termH = 120;
static int g_termScroll = 0;
static bool g_termResizeDragging = false;
static int g_termResizeStartY = 0;
static int g_termResizeStartH = 0;
static bool g_termScrollDragging = false;
static int g_termScrollDragStartY = 0;
static int g_termScrollDragStartPos = 0;
static RECT g_termRect{};
static RECT g_termResizeRect{};
static RECT g_termScrollTrackRect{};
static RECT g_termScrollThumbRect{};
static std::vector<std::wstring> g_termLines;
static std::mutex g_termMutex;

// 拖动窗口边缘时先降频绘制，松手后再按最终尺寸重画，避免壁纸反复重建
static bool g_inSizeMove = false;
static DWORD g_lastResizePaint = 0;

// 服务组件缺失时，标题区显示“一键使用”快捷按钮
static bool g_componentsMissing = false;
static bool HasFile(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static bool DetectComponentsMissing() {
    return !HasFile(g_base + L"\\config.ini")
        || !HasFile(g_base + L"\\bin\\anytime_daemon.exe")
        || !HasFile(g_base + L"\\bin\\anytime_ctl.exe")
        || !HasFile(g_base + L"\\tools\\AndroidFiles\\drive\\AdbDrive.exe");
}
static void RefreshComponentState() {
    g_componentsMissing = DetectComponentsMissing();
}

// 终端高度参与整页布局：底部日志每加高 1px，整页内容就加高 1px
static int UiLayoutH() { return 728 + g_termH + 14 + 34 + 24; }
static int UiContentH(int viewH) { return std::max(viewH, UiPx(UiLayoutH())); }
static int UiMaxScroll(int viewH) { return std::max(0, UiContentH(viewH) - viewH); }
static void UiClampScroll(int viewH) {
    int m = UiMaxScroll(viewH);
    if (g_scrollY < 0) g_scrollY = 0;
    if (g_scrollY > m) g_scrollY = m;
}

static void LoadTermHeight() {
    std::string s = Trim(ReadFileBytes(g_base + L"\\data\\console_term_h.txt"));
    if (s.empty()) return;
    int v = atoi(s.c_str());
    if (v >= 100 && v <= 360) g_termH = v;
}
static void SaveTermHeight() {
    std::string s = std::to_string(g_termH);
    HANDLE hf = CreateFileW((g_base + L"\\data\\console_term_h.txt").c_str(), GENERIC_WRITE,
                            FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(hf, s.data(), (DWORD)s.size(), &w, nullptr);
        CloseHandle(hf);
    }
}

// ---------------- 壁纸与液态玻璃 ----------------
static void ReleaseBackground() {
    if (g_bgBitmap) {
        delete g_bgBitmap;
        g_bgBitmap = nullptr;
    }
    g_bgW = g_bgH = 0;
}

static void WriteAppearanceFile(const std::wstring& path, const std::string& text) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(hf, text.data(), (DWORD)text.size(), &w, nullptr);
    CloseHandle(hf);
}

static void SaveGlassPercent() {
    WriteAppearanceFile(g_base + L"\\data\\console_glass.txt", std::to_string(g_glassPercent));
}

static void SaveWallpaperPath() {
    WriteAppearanceFile(g_base + L"\\data\\console_wallpaper.txt", WideToUtf8(g_wallpaperPath));
}

static void SaveWallpaperEnabled() {
    WriteAppearanceFile(g_base + L"\\data\\console_wallpaper_enabled.txt",
                        g_wallpaperEnabled ? "1" : "0");
}

static void LoadAppearance() {
    std::string g = Trim(ReadFileBytes(g_base + L"\\data\\console_glass.txt"));
    if (!g.empty()) {
        int n = atoi(g.c_str());
        if (n < 0) n = 0;
        if (n > 100) n = 100;
        g_glassPercent = n;
    }
    std::string we = Trim(ReadFileBytes(g_base + L"\\data\\console_wallpaper_enabled.txt"));
    if (!we.empty()) g_wallpaperEnabled = (we != "0");
    std::string p = Trim(ReadFileBytes(g_base + L"\\data\\console_wallpaper.txt"));
    g_wallpaperPath = Utf8ToWide(p);
    if (!g_wallpaperPath.empty() &&
        GetFileAttributesW(g_wallpaperPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_wallpaperPath.clear();
    }
}

static void UiToast(const std::wstring& s) {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    g_toast = s;
    g_toastAt = GetTickCount();
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void DrawRoundedPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float rad) {
    float r = std::max(0.0f, std::min(rad, std::min(w, h) / 2.0f));
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, r * 2, r * 2, 180.0f, 90.0f);
    path.AddArc(x + w - r * 2, y, r * 2, r * 2, 270.0f, 90.0f);
    path.AddArc(x + w - r * 2, y + h - r * 2, r * 2, r * 2, 0.0f, 90.0f);
    path.AddArc(x, y + h - r * 2, r * 2, r * 2, 90.0f, 90.0f);
    path.CloseFigure();
}

static void DrawCoverImage(Gdiplus::Graphics& g, Gdiplus::Image* img, int W, int H,
                           Gdiplus::InterpolationMode mode) {
    int iw = (int)img->GetWidth();
    int ih = (int)img->GetHeight();
    if (iw <= 0 || ih <= 0 || W <= 0 || H <= 0) return;
    float scale = std::max((float)W / iw, (float)H / ih);
    float sw = W / scale;
    float sh = H / scale;
    float sx = (iw - sw) / 2.0f;
    float sy = (ih - sh) / 2.0f;
    g.SetInterpolationMode(mode);
    g.DrawImage(img, Gdiplus::RectF(0, 0, (float)W, (float)H),
                sx, sy, sw, sh, Gdiplus::UnitPixel);
}

static Gdiplus::Bitmap* MakeDefaultBackground(int W, int H) {
    auto* bmp = new Gdiplus::Bitmap(W, H, PixelFormat32bppPARGB);
    if (bmp->GetLastStatus() != Gdiplus::Ok) { delete bmp; return nullptr; }
    Gdiplus::Graphics g(bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    // 无壁纸底：中性石墨 / 暖石色，只做明暗层次，不再放彩色色块
    Gdiplus::Color c1 = g_lightMode ? Gdiplus::Color(255, 236, 233, 226)
                                    : Gdiplus::Color(255, 26, 31, 33);
    Gdiplus::Color c2 = g_lightMode ? Gdiplus::Color(255, 213, 210, 203)
                                    : Gdiplus::Color(255, 9, 12, 13);
    Gdiplus::LinearGradientBrush base(Gdiplus::RectF(0, 0, (float)W, (float)H),
                                      c1, c2, Gdiplus::LinearGradientModeVertical);
    g.FillRectangle(&base, 0, 0, W, H);

    auto soft = [&](float cx, float cy, float rx, float ry,
                    Gdiplus::Color center, Gdiplus::Color edge) {
        Gdiplus::GraphicsPath path;
        path.AddEllipse(cx - rx, cy - ry, rx * 2, ry * 2);
        Gdiplus::PathGradientBrush pgb(&path);
        pgb.SetCenterColor(center);
        int count = 1;
        pgb.SetSurroundColors(&edge, &count);
        g.FillPath(&pgb, &path);
    };

    // 左上大面积柔光，右下轻微压暗，形成摄影棚布光
    soft(W * 0.18f, H * -0.12f, W * 0.85f, H * 0.68f,
         Gdiplus::Color(g_lightMode ? 34 : 18, 255, 255, 255),
         Gdiplus::Color(0, 255, 255, 255));
    soft(W * 0.88f, H * 0.94f, W * 0.62f, H * 0.52f,
         Gdiplus::Color(g_lightMode ? 18 : 30, g_lightMode ? 120 : 0,
                        g_lightMode ? 112 : 0, g_lightMode ? 104 : 0),
         Gdiplus::Color(0, 0, 0, 0));

    // 顶部极淡的白色柔光，避免顶部发死
    int sheenH = std::max(1, H * 38 / 100);
    Gdiplus::LinearGradientBrush sheen(
        Gdiplus::RectF(0, 0, (float)W, (float)sheenH),
        Gdiplus::Color(g_lightMode ? 18 : 14, 255, 255, 255),
        Gdiplus::Color(0, 255, 255, 255),
        Gdiplus::LinearGradientModeVertical);
    g.FillRectangle(&sheen, 0, 0, W, sheenH);

    // 很细的颗粒，抵消大色块的塑料感；只生成一次，滚动不重算
    Gdiplus::Bitmap grain(96, 96, PixelFormat32bppARGB);
    for (int y = 0; y < 96; ++y) {
        for (int x = 0; x < 96; ++x) {
            unsigned v = (unsigned)(x * 73856093u) ^ (unsigned)(y * 19349663u) ^ 0x9e3779b9u;
            v ^= v >> 13;
            v *= 1274126177u;
            BYTE n = (BYTE)(v & 0xff);
            grain.SetPixel(x, y, Gdiplus::Color(g_lightMode ? 3 : 4, n, n, n));
        }
    }
    Gdiplus::TextureBrush grainBrush(&grain, Gdiplus::WrapModeTile);
    g.FillRectangle(&grainBrush, 0, 0, W, H);

    // 四周轻微暗角，把视线收进中间
    Gdiplus::GraphicsPath vignette;
    vignette.AddEllipse(-W * 0.25f, -H * 0.25f, W * 1.5f, H * 1.5f);
    Gdiplus::PathGradientBrush vg(&vignette);
    vg.SetCenterColor(Gdiplus::Color(0, 0, 0, 0));
    Gdiplus::Color edge = g_lightMode ? Gdiplus::Color(22, 92, 86, 78)
                                      : Gdiplus::Color(46, 0, 0, 0);
    int edgeCount = 1;
    vg.SetSurroundColors(&edge, &edgeCount);
    g.FillPath(&vg, &vignette);

    return bmp;
}

static void EnsureBackground(int W, int H) {
    if (g_bgBitmap && g_bgW == W && g_bgH == H) return;
    ReleaseBackground();
    if (!g_gdiplusReady || W <= 0 || H <= 0) return;

    // 壁纸关掉时仍生成一张低饱和柔光底，不用平铺纯色
    if (!g_wallpaperEnabled) {
        g_bgBitmap = MakeDefaultBackground(W, H);
        g_bgW = W;
        g_bgH = H;
        return;
    }

    if (!g_wallpaperPath.empty() &&
        GetFileAttributesW(g_wallpaperPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        Gdiplus::Bitmap img(g_wallpaperPath.c_str());
        if (img.GetLastStatus() == Gdiplus::Ok) {
            auto* out = new Gdiplus::Bitmap(W, H, PixelFormat32bppPARGB);
            if (out->GetLastStatus() == Gdiplus::Ok) {
                Gdiplus::Graphics g(out);
                int sw = std::max(1, W / 5);
                int sh = std::max(1, H / 5);
                Gdiplus::Bitmap small(sw, sh, PixelFormat32bppPARGB);
                Gdiplus::Graphics gs(&small);
                DrawCoverImage(gs, &img, sw, sh, Gdiplus::InterpolationModeHighQualityBicubic);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
                g.DrawImage(&small, Gdiplus::RectF(0, 0, (float)W, (float)H));
                Gdiplus::SolidBrush scrim(g_lightMode
                    ? Gdiplus::Color(38, 20, 28, 26)
                    : Gdiplus::Color(72, 3, 8, 13));
                g.FillRectangle(&scrim, 0, 0, W, H);
                g_bgBitmap = out;
                g_bgW = W;
                g_bgH = H;
                return;
            }
            delete out;
        }
    }
    g_bgBitmap = MakeDefaultBackground(W, H);
    g_bgW = W;
    g_bgH = H;
}

static void UiPanel(HDC dc, int x, int y, int w, int h, COLORREF fill, COLORREF border, int rad);

// 100 只到“厚玻璃”，不做到完全不透明；避免高透明度变成一整块黑塑料
static int GlassFillAlpha(int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    double t = pct / 100.0;
    double v = 150.0 * (1.0 - std::pow(1.0 - t, 1.45));
    return (int)std::lround(v);
}

static void UiGlassPanel(HDC dc, int x, int y, int w, int h, int rad, int alphaPercent = -1) {
    if (!g_gdiplusReady) {
        UiPanel(dc, x, y, w, h, C_PANEL, C_BORDER, rad);
        return;
    }
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath path;
    DrawRoundedPath(path, (float)x, (float)y, (float)w, (float)h, (float)rad);
    int pct = alphaPercent >= 0 ? alphaPercent : g_glassPercent;
    int a = GlassFillAlpha(pct);
    int topA = a;

    // 轻微落影，让玻璃和壁纸分层，不做实时模糊
    Gdiplus::GraphicsPath shadowPath;
    DrawRoundedPath(shadowPath, (float)x, (float)(y + 2), (float)w, (float)h, (float)rad);
    Gdiplus::SolidBrush shadow(g_lightMode ? Gdiplus::Color(24 * a / 255, 20, 38, 30)
                                           : Gdiplus::Color(34 * a / 255, 0, 0, 0));
    g.FillPath(&shadow, &shadowPath);

    // 只做很轻的上浅下深，顶部不再叠白色柔光，避免每张卡上面灰蒙蒙
    Gdiplus::Color cTop = g_lightMode ? Gdiplus::Color(topA, 224, 232, 226)
                                      : Gdiplus::Color(topA, 36, 42, 43);
    Gdiplus::Color cBottom = g_lightMode ? Gdiplus::Color(a, 200, 210, 203)
                                         : Gdiplus::Color(a, 17, 22, 24);
    Gdiplus::LinearGradientBrush fill(Gdiplus::RectF((float)x, (float)y, (float)w, (float)h),
                                      cTop, cBottom, Gdiplus::LinearGradientModeVertical);
    g.FillPath(&fill, &path);

    // 银白外圈 + 内侧白色折射高光，去掉原来的绿色亚克力感
    Gdiplus::Color border = g_lightMode ? Gdiplus::Color(100, 91, 108, 100)
                                        : Gdiplus::Color(112, 238, 244, 241);
    Gdiplus::Pen pen(border, 1.0f);
    g.DrawPath(&pen, &path);

    Gdiplus::GraphicsPath inner;
    DrawRoundedPath(inner, (float)(x + 1), (float)(y + 1),
                    (float)std::max(1, w - 2), (float)std::max(1, h - 2),
                    (float)std::max(1, rad - 1));
    Gdiplus::Pen innerPen(g_lightMode ? Gdiplus::Color(40, 255, 255, 255)
                                      : Gdiplus::Color(48, 255, 255, 255), 1.0f);
    g.DrawPath(&innerPen, &inner);

    // 顶边和底边各压一条细线，形成玻璃厚度
    Gdiplus::Pen topEdge(g_lightMode ? Gdiplus::Color(38, 255, 255, 255)
                                     : Gdiplus::Color(58, 235, 255, 245), 1.0f);
    g.DrawLine(&topEdge, (float)(x + rad), (float)(y + 1), (float)(x + w - rad), (float)(y + 1));
    Gdiplus::Pen bottomEdge(Gdiplus::Color(36, 0, 0, 0), 1.0f);
    g.DrawLine(&bottomEdge, (float)(x + rad), (float)(y + h - 1),
               (float)(x + w - rad), (float)(y + h - 1));
}

static void DrawScrollBar(HDC dc, int W, int H) {
    g_scrollTrackRect = {};
    g_scrollThumbRect = {};
    int maxScroll = UiMaxScroll(H);
    if (maxScroll <= 0) return;

    int top = UiPx(16), bottom = H - UiPx(16);
    int trackH = bottom - top;
    if (trackH < UiPx(48)) return;

    int trackW = UiPx(6);
    int x = W - UiPx(14);
    int contentH = UiContentH(H);
    int thumbH = (int)((long long)trackH * H / contentH);
    if (thumbH < UiPx(36)) thumbH = UiPx(36);
    if (thumbH > trackH) thumbH = trackH;
    int travel = trackH - thumbH;
    int thumbY = top + (maxScroll > 0 ? (int)((long long)g_scrollY * travel / maxScroll) : 0);

    g_scrollTrackRect = {x, top, x + trackW, bottom};
    g_scrollThumbRect = {x, thumbY, x + trackW, thumbY + thumbH};

    UiPanel(dc, x, top, trackW, trackH, RGB(10, 24, 17), RGB(18, 50, 35), trackW / 2);
    COLORREF thumb = g_scrollDragging ? C_TERM_GREEN : RGB(47, 145, 100);
    UiPanel(dc, x, thumbY, trackW, thumbH, thumb, C_TERM_BORDER, trackW / 2);
}

static void ChooseWallpaper(HWND hwnd) {
    wchar_t file[MAX_PATH] = {0};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"图片文件\0*.jpg;*.jpeg;*.png;*.bmp;*.gif\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;

    Gdiplus::Bitmap test(file);
    if (test.GetLastStatus() != Gdiplus::Ok) {
        UiToast(L"这张图读不出来，换 JPG/PNG/BMP 试试喵~");
        return;
    }
    std::wstring dest = g_base + L"\\data\\console_wallpaper.img";
    ReleaseBackground();
    if (_wcsicmp(file, dest.c_str()) != 0) {
        if (!CopyFileW(file, dest.c_str(), FALSE)) {
            UiToast(L"壁纸复制失败，检查 data 目录权限喵~");
            return;
        }
    }
    g_wallpaperPath = dest;
    g_wallpaperEnabled = true;
    SaveWallpaperPath();
    SaveWallpaperEnabled();
    ReleaseBackground();
    UiToast(L"壁纸已更新喵~");
}

static void ResetWallpaper() {
    ReleaseBackground();
    if (g_wallpaperPath.find(L"\\data\\console_wallpaper.img") != std::wstring::npos) {
        DeleteFileW(g_wallpaperPath.c_str());
    }
    g_wallpaperPath.clear();
    g_wallpaperEnabled = true;
    SaveWallpaperPath();
    SaveWallpaperEnabled();
    ReleaseBackground();
    UiToast(L"已恢复默认渐变壁纸喵~");
}

static void UiPanel(HDC dc, int x, int y, int w, int h, COLORREF fill, COLORREF border, int rad) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    if (rad <= 0) Rectangle(dc, x, y, x + w, y + h);
    else RoundRect(dc, x, y, x + w, y + h, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void UiText(HDC dc, const std::wstring& s, int x, int y, int w, int h,
                   COLORREF col, HFONT f, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    RECT r{x, y, x + w, y + h};
    DrawTextW(dc, s.c_str(), -1, &r, fmt);
}

static void UiPill(HDC dc, int x, int y, int w, int h, const std::wstring& s,
                   COLORREF fg, COLORREF bg, COLORREF bd) {
    UiPanel(dc, x, y, w, h, bg, bd, h / 2);
    UiText(dc, s, x, y, w, h, fg, g_fCardSub, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void UiStatusPill(HDC dc, int x, int y, int w, int h, const std::wstring& s, COLORREF accent) {
    UiGlassPanel(dc, x, y, w, h, h / 2, 24);
    SelectObject(dc, g_fCardSub);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    int dot = UiPx(6), gap = UiPx(6);
    int total = dot + gap + sz.cx;
    int sx = x + (w - total) / 2;
    UiPanel(dc, sx, y + (h - dot) / 2, dot, dot, accent, accent, dot / 2);
    UiText(dc, s, sx + dot + gap, y, x + w - (sx + dot + gap), h, C_TEXT,
           g_fCardSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static void UiButton(HDC dc, int id, int x, int y, int w, int h, const std::wstring& label, bool primary) {
    bool pressed = (id == g_pressedId);
    bool hover = (id == g_hoverId) && !pressed;
    int ba = 12 + g_glassPercent * 26 / 100;
    if (pressed) ba = std::min(52, ba + 6);
    else if (hover) ba = std::min(52, ba + 10);
    int yy = y + (pressed ? UiPx(1) : 0);
    int rad = UiPx(10);

    if (!g_gdiplusReady) {
        UiPanel(dc, x, yy, w, h, primary ? C_GREEN : C_PANEL2,
                primary ? C_GREEN : C_BORDER, rad);
    } else {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::GraphicsPath path;
        DrawRoundedPath(path, (float)x, (float)yy, (float)w, (float)h, (float)rad);

        int btnTop = std::min(255, ba + 6);
        Gdiplus::Color cTop, cBottom;
        if (primary) {
            cTop = g_lightMode ? Gdiplus::Color(btnTop, 214, 242, 228)
                               : Gdiplus::Color(btnTop, 52, 92, 76);
            cBottom = g_lightMode ? Gdiplus::Color(ba, 186, 224, 205)
                                  : Gdiplus::Color(ba, 30, 64, 52);
        } else {
            cTop = g_lightMode ? Gdiplus::Color(btnTop, 255, 255, 255)
                               : Gdiplus::Color(btnTop, 62, 70, 72);
            cBottom = g_lightMode ? Gdiplus::Color(ba, 240, 246, 242)
                                  : Gdiplus::Color(ba, 38, 45, 47);
        }
        Gdiplus::LinearGradientBrush fill(Gdiplus::RectF((float)x, (float)yy, (float)w, (float)h),
                                          cTop, cBottom, Gdiplus::LinearGradientModeVertical);
        g.FillPath(&fill, &path);

        Gdiplus::Color border = primary
            ? Gdiplus::Color(118, 82, 211, 164)
            : (g_lightMode ? Gdiplus::Color(84, 91, 108, 100)
                           : Gdiplus::Color(88, 235, 242, 238));
        if (hover || pressed) border = Gdiplus::Color(165, 255, 255, 255);
        Gdiplus::Pen pen(border, 1.0f);
        g.DrawPath(&pen, &path);

        Gdiplus::Pen topEdge(Gdiplus::Color(g_lightMode ? 30 : 38, 255, 255, 255), 1.0f);
        g.DrawLine(&topEdge, (float)(x + rad), (float)(yy + 1),
                   (float)(x + w - rad), (float)(yy + 1));

        // 主按钮只用一颗很小的绿点做提示，不再整块铺绿
        if (primary) {
            Gdiplus::SolidBrush dot(Gdiplus::Color(210, 92, 242, 166));
            g.FillEllipse(&dot, (float)(x + UiPx(12)), (float)(yy + h / 2 - UiPx(2)),
                          (float)UiPx(4), (float)UiPx(4));
        }
    }

    UiText(dc, label, x, yy, w, h, C_TEXT, g_fBtn,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    g_hits.push_back({id, {x, y, x + w, y + h}});
}

static void MakeUiFonts() {
    auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
    del(g_fH1); del(g_fSub); del(g_fLabel); del(g_fLabelStrong); del(g_fValue);
    del(g_fCardSub); del(g_fSection); del(g_fBody); del(g_fBtn); del(g_fMono); del(g_fTerminal);
    int dpi = (int)std::lround(96.0 * g_scale);
    auto mk = [&](int px, bool bold, const wchar_t* face) {
        return CreateFontW(-MulDiv(px, dpi, 96), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    g_fH1      = mk(21, true,  L"Microsoft YaHei UI");
    g_fSub     = mk(12, false, L"Microsoft YaHei UI");
    g_fLabel   = mk(12, false, L"Microsoft YaHei UI");
    g_fLabelStrong = mk(12, true, L"Microsoft YaHei UI");
    g_fValue   = mk(24, true,  L"Microsoft YaHei UI");
    g_fCardSub = mk(11, false, L"Microsoft YaHei UI");
    g_fSection = mk(13, true,  L"Microsoft YaHei UI");
    g_fBody    = mk(12, false, L"Microsoft YaHei UI");
    g_fBtn     = mk(12, false, L"Microsoft YaHei UI");
    g_fMono    = mk(11, false, L"Consolas");
    g_fTerminal= mk(11, false, L"Consolas");
}

static std::wstring U8W(const std::string& s) { return Utf8ToWide(s); }

static void AppendTermLine(const std::wstring& raw) {
    std::wstring line = raw;
    if (line.size() > 220) line = line.substr(0, 217) + L"...";
    {
        std::lock_guard<std::mutex> lk(g_termMutex);
        g_termLines.push_back(line);
        if (g_termLines.size() > 400) g_termLines.erase(g_termLines.begin());
        g_termScroll = 0;  // 有新日志时回到最新一行
    }
    if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 8, 0, 0);
}

static bool DriveLetterInUse(char c) {
    DWORD mask = GetLogicalDrives();
    if (c < 'A' || c > 'Z') return true;
    return (mask & (1u << (c - 'A'))) != 0;
}

static void CommitNameEdit(bool save) {
    if (!g_nameEdit || g_nameEditRow < 0) return;
    int row = g_nameEditRow;
    std::string serial = g_nameEditSerial;
    g_nameEditRow = -1;
    g_nameEditSerial.clear();

    int len = GetWindowTextLengthW(g_nameEdit);
    std::wstring wtext(len + 1, 0);
    GetWindowTextW(g_nameEdit, &wtext[0], len + 1);
    wtext.resize((size_t)len);
    ShowWindow(g_nameEdit, SW_HIDE);
    g_nameEditFrame = {};
    if (!save) {
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }

    DeviceRow* dev = nullptr;
    for (auto& d : g_state.devices) {
        if (d.serial == serial) { dev = &d; break; }
    }
    if (!dev) {
        AppendTermLine(L"> 这台设备已经掉线，名字没有保存，喵~");
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    (void)row;

    std::string text = Trim(WideToUtf8(wtext));
    std::string newLetter;
    std::string name = text;
    if (text.size() >= 2 && std::isalpha((unsigned char)text[0]) && text[1] == ':') {
        char c = (char)std::toupper((unsigned char)text[0]);
        newLetter = std::string(1, c) + ":";
        name = Trim(text.substr(2));
    } else if (text.size() == 1 && std::isalpha((unsigned char)text[0])) {
        char c = (char)std::toupper((unsigned char)text[0]);
        newLetter = std::string(1, c) + ":";
        name.clear();
    }

    std::wstring oldDrive = Utf8ToWide(dev->drive);
    if (!newLetter.empty() && newLetter != dev->drive) {
        if (DriveLetterInUse(newLetter[0])) {
            AppendTermLine(L"> 盘符 " + Utf8ToWide(newLetter) + L" 已经被占用，没有改，喵~");
        } else if (UpdateMountLetter(serial, newLetter)) {
            AppendTermLine(L"> 盘符 " + oldDrive + L" 已改成 " + Utf8ToWide(newLetter)
                           + L"，重启服务后生效，喵~");
        } else {
            AppendTermLine(L"> 盘符映射文件写入失败，检查 data 目录权限喵~");
        }
    }

    std::wstring wname = Utf8ToWide(name);
    if (wname.size() > 9) {
        wname.resize(9);
        name = WideToUtf8(wname);
    }
    if (!name.empty()) {
        g_driveNames[LowerKey(serial)] = name;
        SaveDriveNames();
        dev->label = name;
        bool ok = TryRenameVolume(dev->drive, name);
        AppendTermLine(L"> 盘符名字已保存：" + oldDrive + L"  " + Utf8ToWide(name) + L"，喵~");
        AppendTermLine(ok ? L"  [说明] 已直接改 Windows 卷标，资源管理器里会同步显示。"
                          : L"  [说明] 已保存；如果正在传输，会等传完再重挂该盘，不会打断传输。");
    } else {
        auto it = g_driveNames.find(LowerKey(serial));
        if (it != g_driveNames.end()) {
            g_driveNames.erase(it);
            SaveDriveNames();
        }
        dev->label.clear();
        AppendTermLine(L"> 已恢复默认盘符名字，喵~");
    }
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, TRUE);
}

static LRESULT CALLBACK NameEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) { CommitNameEdit(true); return 0; }
        if (wp == VK_ESCAPE) { CommitNameEdit(false); return 0; }
    }
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    if (msg == WM_KILLFOCUS) CommitNameEdit(true);
    return CallWindowProc(g_nameEditOldProc, h, msg, wp, lp);
}

static void EnsureNameEdit(HWND parent) {
    if (g_nameEdit) return;
    g_nameEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | ES_AUTOHSCROLL | ES_LEFT,
        0, 0, 10, 10, parent, (HMENU)9001, GetModuleHandleW(nullptr), nullptr);
    if (!g_nameEdit) return;
    // 去掉系统主题的白色输入框外观，交给 WM_CTLCOLOREDIT 画成玻璃字段
    typedef HRESULT (WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (ux) {
        auto pfn = (PFN_SetWindowTheme)GetProcAddress(ux, "SetWindowTheme");
        if (pfn) pfn(g_nameEdit, L" ", L" ");
        FreeLibrary(ux);
    }
    SendMessageW(g_nameEdit, WM_SETFONT, (WPARAM)g_fLabelStrong, TRUE);
    SendMessageW(g_nameEdit, EM_SETLIMITTEXT, 48, 0);
    SendMessageW(g_nameEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(UiPx(6), UiPx(6)));
    g_nameEditOldProc = (WNDPROC)SetWindowLongPtrW(g_nameEdit, GWLP_WNDPROC, (LONG_PTR)NameEditProc);
    ShowWindow(g_nameEdit, SW_HIDE);
}

static void StartDriveNameEdit(HWND h, int index, const RECT& cell) {
    if (index < 0 || index >= (int)g_state.devices.size()) return;
    EnsureNameEdit(h);
    if (!g_nameEdit) return;
    g_nameEditRow = index;
    g_nameEditSerial = g_state.devices[index].serial;
    g_nameEditFrame = cell;
    SetWindowTextW(g_nameEdit, DriveCellText(g_state.devices[index]).c_str());
    int inset = UiPx(3);
    int x = cell.left + inset;
    int y = cell.top - g_scrollY + inset;
    int w = cell.right - cell.left - inset * 2;
    int hh = cell.bottom - cell.top - inset * 2;
    MoveWindow(g_nameEdit, x, y, w, hh, TRUE);
    RECT fr{0, UiPx(3), w - UiPx(12), hh};
    SendMessageW(g_nameEdit, EM_SETRECT, 0, (LPARAM)&fr);
    ShowWindow(g_nameEdit, SW_SHOW);
    SetFocus(g_nameEdit);
    int textLen = GetWindowTextLengthW(g_nameEdit);
    SendMessageW(g_nameEdit, EM_SETSEL, textLen, textLen);
    InvalidateRect(h, nullptr, TRUE);
}

static int TermVisibleLines() {
    return std::max(1, (g_termH - 40) / 16);
}

static int TermMaxScroll() {
    std::lock_guard<std::mutex> lk(g_termMutex);
    return std::max(0, (int)g_termLines.size() - TermVisibleLines());
}

static std::wstring ActionLabel(const std::string& name) {
    if (name == "restart") return L"重启服务";
    if (name == "start_ftp") return L"启动电脑 FTP";
    if (name == "stop_ftp") return L"停止电脑 FTP";
    if (name == "sync_pc") return L"刷新连接";
    if (name == "backup") return L"一键备份";
    if (name == "open_shared") return L"打开共享目录";
    if (name == "open_logs") return L"查看日志";
    if (name == "quit") return L"退出控制台";
    if (name == "one_click") return L"一键使用";
    if (name == "init_config") return L"初始化配置";
    if (name == "stop_all") return L"停止全部";
    if (name == "uninstall") return L"一键卸载";
    return U8W(name);
}

static std::wstring ActionExplain(const std::string& name) {
    if (name == "restart") return L"停止旧守护进程，再重新拉起 FTP、ADB 监听和设备挂载。";
    if (name == "start_ftp") return L"启动电脑端 FTP，让手机能通过 ftp:// 地址访问共享空间。";
    if (name == "stop_ftp") return L"只停止电脑端 FTP，守护进程和其他功能继续运行。";
    if (name == "sync_pc") return L"刷新本机 IP 和 FTP 信息，只给缺失档案的设备补推配置。";
    if (name == "backup") return L"备份配置、数据和模块到备份目录，不改动正在运行的服务。";
    if (name == "open_shared") return L"用资源管理器打开电脑端 FTP 共享空间。";
    if (name == "open_logs") return L"用记事本打开守护日志，方便排查设备连接问题。";
    if (name == "quit") return L"关闭这个控制台窗口，后台守护服务不会被停止。";
    if (name == "one_click") return L"检查配置和运行环境，缺配置时先初始化，然后启动服务。";
    if (name == "init_config") return L"打开配置向导，设置 ADB/FTP 端口、账号密码和共享目录。";
    if (name == "stop_all") return L"停止守护进程、FTP 和挂载，不会删除项目文件。";
    if (name == "uninstall") return L"停止服务并卸载 WinFsp 驱动，不会删除项目文件。";
    return L"执行这个操作，结果会显示在下面。";
}

static void AppendActionDone(const std::string& name, int code, const std::string& out) {
    std::wstring label = ActionLabel(name);
    if (code == 0 && out.find("已打开脚本窗口") != std::string::npos) {
        AppendTermLine(L"[窗口] " + label + L"：脚本窗口已打开，按里面的提示操作喵~");
        return;
    }
    std::wstring head = (code == 0 ? L"[完成] " : L"[失败] ") + label
                      + L"，退出码 " + std::to_wstring(code)
                      + (code == 0 ? L"，喵~" : L"，喵…请检查上面的输出或 logs 目录");
    AppendTermLine(head);

    std::istringstream in(out);
    std::string line;
    int shown = 0;
    while (std::getline(in, line) && shown < 4) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        line = Trim(line);
        if (line.empty()) continue;
        AppendTermLine(L"  │ " + U8W(line));
        ++shown;
    }
}

static void InitTermLog() {
    {
        std::lock_guard<std::mutex> lk(g_termMutex);
        g_termLines.clear();
        g_termScroll = 0;
    }
    AppendTermLine(L"> ADB-FTP PE Anytime 控制台已启动，喵~");
    AppendTermLine(L"  [说明] 每个按钮做了什么、原始输出和结果都会解释在这里；滚轮翻日志，拖底部横条调高度。");
    int total = (int)g_state.logs.size();
    int start = total > 4 ? total - 4 : 0;
    for (int i = start; i < total; ++i)
        AppendTermLine(L"[守护] " + U8W(g_state.logs[i]));
}

static std::wstring UiAddr() {
    if (g_state.ip.empty()) return L"";
    return L"ftp://" + U8W(g_state.ip) + L":" + std::to_wstring(g_state.ftpPort);
}

static void UiCopy(const std::wstring& s) {
    if (s.empty()) {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_toast = L"还没有可复制的内容喵~";
        g_toastAt = GetTickCount();
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (OpenClipboard(g_hwnd)) {
        EmptyClipboard();
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
        if (h) {
            void* p = GlobalLock(h);
            if (p) {
                memcpy(p, s.c_str(), (s.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
            }
        }
        CloseClipboard();
    }
    std::lock_guard<std::mutex> lk(g_uiMutex);
    g_toast = L"已复制到剪贴板喵~";
    g_toastAt = GetTickCount();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void UiStartAction(const std::string& name) {
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        if (!g_busy.empty()) return;
        g_busy = name;
        g_toast.clear();
    }
    AppendTermLine(L"> " + ActionLabel(name) + L"：开始执行，喵~");
    AppendTermLine(L"  [说明] " + ActionExplain(name));
    InvalidateRect(g_hwnd, nullptr, FALSE);
    if (name == "quit") {
        g_quit = true;
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        return;
    }
    WriteLogLine("ui action=" + name);
    std::thread([name]() {
        int code = 0;
        std::string full = RunAction(name, &code);
        WriteLogLine("ui action done=" + name + " exit=" + std::to_string(code));
        std::string first = full;
        size_t nl = first.find('\n');
        if (nl != std::string::npos) first = first.substr(0, nl);
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_busy.clear();
            g_toast = Utf8ToWide(first.empty() ? (code == 0 ? "完成喵~" : "执行失败喵~") : first);
            g_toastAt = GetTickCount();
        }
        AppendActionDone(name, code, full);
        if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 7, 0, 0);
    }).detach();
}

static void DrawAppearancePanel(HDC mem, int W) {
    int w = UiPx(292), h = UiPx(260);
    int x = W - UiPx(24) - w;
    int y = UiPx(64);
    g_appearanceRect = {x, y, x + w, y + h};
    UiGlassPanel(mem, x, y, w, h, UiPx(18), 96);
    UiText(mem, L"外观", x + UiPx(16), y + UiPx(12), w - UiPx(52), UiPx(22), C_TEXT, g_fSection);
    UiButton(mem, 34, x + w - UiPx(40), y + UiPx(10), UiPx(26), UiPx(24), L"×", false);
    UiButton(mem, 30, x + UiPx(16), y + UiPx(42), w - UiPx(32), UiPx(34), L"更换壁纸", true);
    UiButton(mem, 31, x + UiPx(16), y + UiPx(82), w - UiPx(32), UiPx(34), L"恢复默认壁纸", false);

    // 壁纸开关：关掉后直接用纯色底，不再读取壁纸文件
    int swW = UiPx(48), swH = UiPx(26);
    int swX = x + w - UiPx(16) - swW;
    int swY = y + UiPx(122);
    g_wallpaperSwitchRect = {swX, swY, swX + swW, swY + swH};
    UiText(mem, L"壁纸背景", x + UiPx(16), swY, w - UiPx(80), swH,
           C_LABEL_STRONG, g_fLabelStrong);
    UiPanel(mem, swX, swY, swW, swH,
            g_wallpaperEnabled ? (g_lightMode ? C_GREENBG : RGB(38, 68, 58)) : C_PANEL2,
            g_wallpaperEnabled ? C_GREEN : C_BORDER, swH / 2);
    int knobD = UiPx(20);
    int knobX = g_wallpaperEnabled ? (swX + swW - knobD - UiPx(3)) : (swX + UiPx(3));
    UiPanel(mem, knobX, swY + UiPx(3), knobD, knobD,
            RGB(248, 252, 250), g_wallpaperEnabled ? C_GREEN : C_BORDER, knobD / 2);

    UiText(mem, L"玻璃透明度", x + UiPx(16), y + UiPx(164), UiPx(130), UiPx(18), C_DIM, g_fLabel);
    std::wstring pct = std::to_wstring(g_glassPercent) + L"%";
    UiText(mem, pct, x + w - UiPx(86), y + UiPx(164), UiPx(70), UiPx(18), C_TEXT, g_fBody,
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    int trackX = x + UiPx(16);
    int trackW = w - UiPx(32);
    int trackH = UiPx(6);
    int trackY = y + UiPx(196);
    int thumbD = UiPx(18);
    int head = thumbD / 2;
    int usable = trackW - thumbD;
    int thumbX = trackX + head + usable * g_glassPercent / 100;
    g_glassSliderRect = {trackX, trackY - UiPx(8), trackX + trackW, trackY + thumbD + UiPx(8)};
    g_glassSliderThumbRect = {thumbX - head, trackY - (thumbD - trackH) / 2,
                              thumbX + head, trackY - (thumbD - trackH) / 2 + thumbD};

    UiPanel(mem, trackX, trackY, trackW, trackH, C_PANEL2, C_BORDER, trackH / 2);
    UiPanel(mem, trackX, trackY, std::max(trackH, thumbX - trackX), trackH,
            C_GREEN, C_GREEN, trackH / 2);
    UiPanel(mem, thumbX - head, trackY - (thumbD - trackH) / 2, thumbD, thumbD,
            g_glassSliderDragging ? C_PRIMARY_PRESS : C_TEXT, C_GREEN, thumbD / 2);
    UiText(mem, L"0", trackX, trackY + UiPx(15), UiPx(30), UiPx(16), C_DIM, g_fCardSub);
    UiText(mem, L"100", trackX + trackW - UiPx(40), trackY + UiPx(15), UiPx(40), UiPx(16),
           C_DIM, g_fCardSub, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    UiText(mem, L"0 全透明，100 最实；最高档仍保留透光", x + UiPx(16), y + UiPx(232),
           w - UiPx(32), UiPx(16), C_DIM, g_fCardSub);
}

static void SetGlassFromX(int px) {
    int left = g_glassSliderRect.left + UiPx(9);
    int right = g_glassSliderRect.right - UiPx(9);
    if (right <= left) return;
    int pct = (px - left) * 100 / (right - left);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g_glassPercent = pct;
}

static void UiPaint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) { EndPaint(hwnd, &ps); return; }
    UiClampScroll(H);
    int contentH = UiContentH(H);

    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -contentH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) { DeleteDC(mem); EndPaint(hwnd, &ps); return; }
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    // 拖动缩放时直接拉伸已有背景，避免每一帧都重新裁切/模糊壁纸
    if (!g_inSizeMove) EnsureBackground(W, contentH);
    if (g_bgBitmap) {
        Gdiplus::Graphics g(mem);
        g.DrawImage(g_bgBitmap, 0, 0, W, contentH);
    } else {
        RECT contentRc{0, 0, W, contentH};
        HBRUSH bg = CreateSolidBrush(C_BG);
        FillRect(mem, &contentRc, bg);
        DeleteObject(bg);
    }

    // 白天模式压一层青灰，避免壁纸和玻璃一起发白
    if (g_lightMode && g_gdiplusReady) {
        Gdiplus::Graphics g(mem);
        Gdiplus::SolidBrush scrim(Gdiplus::Color(34, 24, 33, 30));
        g.FillRectangle(&scrim, 0, 0, W, contentH);
    }

    g_hits.clear();
    int M = UiPx(24);
    int CW = W - 2 * M;

    // 顶部品牌区
    int hy = UiPx(16);
    UiGlassPanel(mem, M, hy - UiPx(8), CW, UiPx(60), UiPx(18));
    UiGlassPanel(mem, M, hy, UiPx(44), UiPx(44), UiPx(12), 52);
    UiText(mem, L"AF", M, hy, UiPx(44), UiPx(44), C_TEXT, g_fH1,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    int pillH = UiPx(28);
    int pw2 = UiPx(100), pw1 = UiPx(112), pgap = UiPx(8);
    int px2 = W - M - pw2;
    int px1 = px2 - pgap - pw1;
    int themeW = UiPx(92);
    int themeX = px1 - pgap - themeW;
    int lookW = UiPx(76);
    int lookX = themeX - pgap - lookW;
    int pillY = hy + UiPx(7);

    // 组件缺失时，在标题右侧插一个“一键使用”，标题文字自动让位
    int oneW = UiPx(96);
    int oneX = lookX - pgap - oneW;
    int titleRight = g_componentsMissing ? (oneX - pgap) : lookX;

    UiText(mem, L"ADB-FTP PE Anytime", M + UiPx(56), hy - UiPx(2),
           titleRight - (M + UiPx(56)) - UiPx(12), UiPx(30), C_TEXT, g_fH1);

    std::wstring sub = L"只在本机运行 · 关闭窗口不影响服务";
    COLORREF subColor = C_DIM;
    bool busy = false;
    std::wstring toast;
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        busy = !g_busy.empty();
        if (busy) {
            sub = L"正在执行：" + U8W(g_busy) + L"…";
            subColor = C_GREEN;
        } else if (!g_toast.empty() && GetTickCount() - g_toastAt < 5000) {
            sub = g_toast;
            subColor = C_GREEN;
        }
    }
    UiText(mem, sub, M + UiPx(56), hy + UiPx(25),
           titleRight - (M + UiPx(56)) - UiPx(12), UiPx(18), subColor, g_fSub);

    if (g_componentsMissing)
        UiButton(mem, 40, oneX, pillY, oneW, pillH, L"一键使用", true);

    UiButton(mem, 21, lookX, pillY, lookW, pillH, L"外观", false);
    UiButton(mem, 20, themeX, pillY, themeW, pillH,
             g_lightMode ? L"黑夜模式" : L"白天模式", false);

    if (g_state.daemon)
        UiStatusPill(mem, px1, pillY, pw1, pillH, L"守护运行中", C_GREEN);
    else
        UiStatusPill(mem, px1, pillY, pw1, pillH, L"守护已停止", C_RED);
    if (g_state.ftp)
        UiStatusPill(mem, px2, pillY, pw2, pillH, L"FTP 已监听", C_GREEN);
    else
        UiStatusPill(mem, px2, pillY, pw2, pillH, L"FTP 未监听", C_RED);

    // 四张状态卡
    int cardY = UiPx(78), cardH = UiPx(90), cgap = UiPx(12);
    int cardW = (CW - 3 * cgap) / 4;
    for (int i = 0; i < 4; ++i) {
        int x = M + i * (cardW + cgap);
        UiGlassPanel(mem, x, cardY, cardW, cardH, UiPx(16));
        std::wstring label, value, note;
        COLORREF vc = C_TEXT;
        COLORREF dot = C_GREEN;
        bool hasDot = true;
        if (i == 0) {
            label = L"守护进程";
            value = g_state.daemon ? L"运行中" : L"已停止";
            note = g_state.daemon ? (L"PID " + std::to_wstring(g_state.pid)) : L"未启动";
            vc = g_state.daemon ? C_TEXT : C_RED;
            dot = g_state.daemon ? C_GREEN : C_RED;
        } else if (i == 1) {
            label = L"电脑 FTP";
            value = g_state.ftp ? L"监听中" : L"未监听";
            note = L"端口 " + std::to_wstring(g_state.ftpPort);
            vc = g_state.ftp ? C_TEXT : C_RED;
            dot = g_state.ftp ? C_GREEN : C_RED;
        } else if (i == 2) {
            label = L"无线 ADB 端口";
            value = std::to_wstring(g_state.adbPort);
            note = L"手机调试端口";
            hasDot = false;
        } else {
            label = L"在线设备";
            value = std::to_wstring(g_state.online);
            note = L"已连接电脑";
            vc = g_state.online > 0 ? C_TEXT : C_RED;
            dot = g_state.online > 0 ? C_GREEN : C_RED;
        }
        UiText(mem, label, x + UiPx(14), cardY + UiPx(10), cardW - UiPx(34), UiPx(16), C_DIM, g_fLabel);
        if (hasDot) {
            UiPanel(mem, x + cardW - UiPx(22), cardY + UiPx(15), UiPx(6), UiPx(6),
                    dot, dot, UiPx(3));
        }
        UiText(mem, value, x + UiPx(14), cardY + UiPx(30), cardW - UiPx(28), UiPx(34), vc, g_fValue);
        UiText(mem, note, x + UiPx(14), cardY + UiPx(66), cardW - UiPx(28), UiPx(16), C_DIM, g_fCardSub);
    }

    // 连接信息
    int cy = UiPx(182), ch = UiPx(204);
    UiGlassPanel(mem, M, cy, CW, ch, UiPx(16));
    UiText(mem, L"连接信息", M + UiPx(16), cy + UiPx(10), UiPx(160), UiPx(20), C_TEXT, g_fSection);
    if (!g_state.started.empty()) {
        UiText(mem, L"服务启动于 " + U8W(g_state.started), M + CW - UiPx(360), cy + UiPx(11),
               UiPx(344), UiPx(18), C_DIM, g_fCardSub, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    const wchar_t* labels[4] = {L"电脑 FTP 地址", L"FTP 用户名", L"FTP 密码", L"局域网 IP"};
    std::wstring vals[4];
    vals[0] = UiAddr();
    if (vals[0].empty()) vals[0] = L"等待电脑端连接…";
    vals[1] = U8W(g_state.user);
    vals[2] = g_showPass ? U8W(g_state.pass) : (g_state.pass.empty() ? L"" : L"••••••");
    vals[3] = g_state.ip.empty() ? L"—" : U8W(g_state.ip);

    int rowY = cy + UiPx(42), rowH = UiPx(38);
    int copyW = UiPx(64), copyH = UiPx(26);
    int copyX = M + CW - UiPx(16) - copyW;
    for (int r = 0; r < 4; ++r) {
        int ry = rowY + r * rowH;
        UiText(mem, labels[r], M + UiPx(16), ry, UiPx(112), rowH, C_LABEL_STRONG, g_fLabelStrong);
        UiText(mem, vals[r], M + UiPx(132), ry, copyX - (M + UiPx(132)) - UiPx(12), rowH,
               C_TEXT, g_fBody);
        UiButton(mem, 11 + r, copyX, ry + UiPx(6), copyW, copyH, L"复制", false);
        if (r == 2) {
            int showW = UiPx(56);
            int showX = copyX - UiPx(8) - showW;
            UiButton(mem, 14, showX, ry + UiPx(6), showW, copyH, g_showPass ? L"隐藏" : L"显示", false);
        }
        if (r < 3) {
            HPEN pen = CreatePen(PS_SOLID, 1, C_BORDER);
            HGDIOBJ op = SelectObject(mem, pen);
            MoveToEx(mem, M + UiPx(16), ry + rowH - 1, nullptr);
            LineTo(mem, M + CW - UiPx(16), ry + rowH - 1);
            SelectObject(mem, op);
            DeleteObject(pen);
        }
    }

    // 设备与挂载
    int dy = UiPx(400), dh = UiPx(188);
    UiGlassPanel(mem, M, dy, CW, dh, UiPx(16));
    UiText(mem, L"设备与挂载", M + UiPx(16), dy + UiPx(10), UiPx(180), UiPx(20), C_TEXT, g_fSection);
    if (!g_state.renamePhase.empty()) {
        std::wstring rs = U8W(g_state.renameDrive) + L" → " + U8W(g_state.renameName);
        std::wstring msg;
        COLORREF rc = C_GREEN;
        if (g_state.renamePhase == "pending") {
            msg = L"改名排队：" + rs + L"（等传输结束）";
            rc = C_AMBER;
        } else if (g_state.renamePhase == "applying") {
            msg = L"正在重挂 " + U8W(g_state.renameDrive) + L" 应用新名字…";
        } else {
            msg = L"已应用：" + rs;
        }
        UiText(mem, msg, M + CW - UiPx(436), dy + UiPx(11),
               UiPx(420), UiPx(18), rc, g_fCardSub,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        UiText(mem, L"点盘符名字可直接改", M + CW - UiPx(226), dy + UiPx(11),
               UiPx(210), UiPx(18), C_DIM, g_fCardSub,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    g_driveNameHits.clear();
    int innerX = M + UiPx(16), innerW = CW - UiPx(32);
    int c1 = innerX;
    int c2 = innerX + (int)(innerW * 0.32);
    int c3 = innerX + (int)(innerW * 0.64);
    int c4 = innerX + (int)(innerW * 0.80);
    int hy2 = dy + UiPx(42);
    UiText(mem, L"型号", c1, hy2, c2 - c1, UiPx(18), C_LABEL_STRONG, g_fLabelStrong);
    UiText(mem, L"序列号", c2, hy2, c3 - c2, UiPx(18), C_LABEL_STRONG, g_fLabelStrong);
    UiText(mem, L"盘符 / 名字", c3, hy2, c4 - c3, UiPx(18), C_LABEL_STRONG, g_fLabelStrong);
    UiText(mem, L"状态", c4, hy2, innerX + innerW - c4, UiPx(18), C_LABEL_STRONG, g_fLabelStrong,
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    int dry = dy + UiPx(66), drh = UiPx(34);
    if (g_state.devices.empty()) {
        UiText(mem, L"还没有挂载记录，插上手机后点「重启服务」试试喵~", c1, dry + UiPx(6),
               innerW, UiPx(24), C_DIM, g_fBody);
    } else {
        int n = (int)g_state.devices.size();
        int show = n > 3 ? 3 : n;
        for (int i = 0; i < show; ++i) {
            auto& d = g_state.devices[i];
            int ry = dry + i * drh;
            UiText(mem, U8W(d.model), c1, ry, c2 - c1 - UiPx(8), drh, C_TEXT, g_fBody);
            UiText(mem, U8W(d.serial), c2, ry, c3 - c2 - UiPx(8), drh, C_TEXT, g_fLabelStrong);
            UiText(mem, DriveCellText(d), c3, ry, c4 - c3 - UiPx(8), drh,
                   C_LABEL_STRONG, g_fLabelStrong);
            RECT nameCell{c3, ry, c4 - UiPx(8), ry + drh};
            g_driveNameHits.push_back({nameCell, i});
            bool ok = (d.state == "mounted");
            COLORREF fg = ok ? C_GREEN : C_AMBER;
            COLORREF bgc = ok ? C_GREENBG : C_AMBERBG;
            int pillW = UiPx(70), pillH2 = UiPx(22);
            UiPill(mem, innerX + innerW - pillW, ry + (drh - pillH2) / 2, pillW, pillH2,
                   U8W(d.state), fg, bgc, bgc);
            if (i < show - 1) {
                HPEN pen = CreatePen(PS_SOLID, 1, C_BORDER);
                HGDIOBJ op = SelectObject(mem, pen);
                MoveToEx(mem, innerX, ry + drh - 1, nullptr);
                LineTo(mem, innerX + innerW, ry + drh - 1);
                SelectObject(mem, op);
                DeleteObject(pen);
            }
        }
        if (n > 3) {
            UiText(mem, L"还有 " + std::to_wstring(n - 3) + L" 台…", M + CW - UiPx(140),
                   dy + UiPx(11), UiPx(124), UiPx(18), C_DIM, g_fCardSub,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // 操作
    int ay = UiPx(602), ah = UiPx(112);
    UiGlassPanel(mem, M, ay, CW, ah, UiPx(16));
    UiText(mem, L"操作", M + UiPx(16), ay + UiPx(8), UiPx(120), UiPx(20), C_TEXT, g_fSection);

    const wchar_t* btns[8] = {L"重启服务", L"启动电脑 FTP", L"停止电脑 FTP", L"刷新连接",
                              L"一键备份", L"打开共享目录", L"查看日志", L"退出控制台"};
    int bgap = UiPx(10);
    int btnW = (CW - UiPx(32) - 7 * bgap) / 8;
    int btnH = UiPx(36);
    int by = ay + UiPx(34);
    for (int i = 0; i < 8; ++i) {
        int x = M + UiPx(16) + i * (btnW + bgap);
        UiButton(mem, i + 1, x, by, btnW, btnH, btns[i], i == 0);
    }
    UiText(mem, L"新设备上线会直接覆盖本机档案；刷新连接只补缺失档案。",
           M + UiPx(16), ay + UiPx(78), CW - UiPx(32), UiPx(18), C_TEXT, g_fBody);

    // 底部终端风日志框（高度可拖、内容可滚动）
    int ly = UiPx(728), lh = UiPx(g_termH);
    g_termRect = {M, ly, M + CW, ly + lh};
    UiPanel(mem, M, ly, CW, lh, C_TERM_BG, C_TERM_BORDER, UiPx(6));
    UiText(mem, L"●", M + UiPx(14), ly + UiPx(7), UiPx(14), UiPx(18),
           C_TERM_GREEN, g_fTerminal);
    UiText(mem, L"C:\\ADB-FTP PE Anytime>", M + UiPx(30), ly + UiPx(7),
           CW - UiPx(280), UiPx(18), C_TERM_GREEN, g_fTerminal);
    UiText(mem, L"按钮日志 · 滚轮翻看", M + CW - UiPx(210), ly + UiPx(7),
           UiPx(194), UiPx(18), C_TERM_DIM, g_fTerminal,
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    HPEN termPen = CreatePen(PS_SOLID, 1, C_TERM_BORDER);
    HGDIOBJ oldTermPen = SelectObject(mem, termPen);
    MoveToEx(mem, M + UiPx(14), ly + UiPx(28), nullptr);
    LineTo(mem, M + CW - UiPx(14), ly + UiPx(28));
    SelectObject(mem, oldTermPen);
    DeleteObject(termPen);

    int lineY = ly + UiPx(34), lineH = UiPx(16);
    int visible = std::max(1, (g_termH - 40) / 16);
    std::vector<std::wstring> termSnapshot;
    {
        std::lock_guard<std::mutex> lk(g_termMutex);
        termSnapshot = g_termLines;
    }
    int termTotal = (int)termSnapshot.size();
    int termMax = std::max(0, termTotal - visible);
    if (g_termScroll > termMax) g_termScroll = termMax;
    if (g_termScroll < 0) g_termScroll = 0;
    if (termTotal == 0) {
        UiText(mem, L"> 等待按钮操作…喵~", M + UiPx(16), lineY,
               CW - UiPx(44), lineH, C_TERM_DIM, g_fTerminal);
    } else {
        int end = termTotal - g_termScroll;
        int start = std::max(0, end - visible);
        for (int i = start; i < end; ++i) {
            const std::wstring& s = termSnapshot[i];
            COLORREF c = C_TERM_GREEN;
            if (s.rfind(L"  [说明]", 0) == 0 || s.rfind(L"[守护]", 0) == 0) c = C_TERM_DIM;
            else if (s.rfind(L"[失败]", 0) == 0) c = C_RED;
            else if (s.rfind(L"  │", 0) == 0) c = RGB(166, 226, 178);
            UiText(mem, s, M + UiPx(16), lineY + (i - start) * lineH,
                   CW - UiPx(44), lineH, c, g_fTerminal);
        }
    }

    // 终端内部细滚动条：只在内容超过可见行时出现
    g_termScrollTrackRect = {};
    g_termScrollThumbRect = {};
    if (termMax > 0) {
        int trackW = UiPx(4);
        int trackX = M + CW - UiPx(10);
        int trackTop = ly + UiPx(34);
        int trackBottom = ly + lh - UiPx(7);
        int trackH = trackBottom - trackTop;
        int thumbH = std::max(UiPx(20), (int)((long long)trackH * visible / termTotal));
        if (thumbH > trackH) thumbH = trackH;
        int travel = trackH - thumbH;
        int thumbY = trackTop + (int)((long long)(termMax - g_termScroll) * travel / termMax);
        g_termScrollTrackRect = {trackX, trackTop, trackX + trackW, trackBottom};
        g_termScrollThumbRect = {trackX, thumbY, trackX + trackW, thumbY + thumbH};
        UiPanel(mem, trackX, trackTop, trackW, trackH, RGB(3, 16, 10), C_TERM_BORDER, trackW / 2);
        UiPanel(mem, trackX, thumbY, trackW, thumbH,
                g_termScrollDragging ? C_TERM_GREEN : C_TERM_DIM, C_TERM_BORDER, trackW / 2);
    }

    // 拖这条小横杠可以上下调整日志高度
    int rhy = ly + lh + UiPx(2);
    g_termResizeRect = {M, rhy, M + CW, rhy + UiPx(10)};
    int gripW = UiPx(44);
    UiPanel(mem, M + CW / 2 - gripW / 2, rhy + UiPx(4), gripW, UiPx(3),
            C_TERM_DIM, C_TERM_DIM, UiPx(2));

    // 终端日志下方：脚本功能按钮一排
    int sy = ly + lh + UiPx(14), sh = UiPx(34);
    UiText(mem, L"脚本", M + UiPx(4), sy, UiPx(44), sh, C_TEXT, g_fSection);
    const wchar_t* sbtns[4] = {L"一键使用", L"初始化配置", L"停止全部", L"一键卸载"};
    int sgap = UiPx(8);
    int sx = M + UiPx(54);
    int sbW = (CW - UiPx(54) - 3 * sgap) / 4;
    for (int i = 0; i < 4; ++i) {
        UiButton(mem, 50 + i, sx + i * (sbW + sgap), sy, sbW, sh, sbtns[i], i == 0);
    }

    if (g_nameEditRow >= 0 && g_nameEditFrame.right > g_nameEditFrame.left) {
        RECT r = g_nameEditFrame;
        r.left -= UiPx(2); r.top -= UiPx(2);
        r.right += UiPx(2); r.bottom += UiPx(2);
        UiPanel(mem, r.left, r.top, r.right - r.left, r.bottom - r.top,
                EditFillColor(), EditBorderColor(), UiPx(9));
    }

    if (g_appearanceOpen) DrawAppearancePanel(mem, W);

    BitBlt(hdc, 0, 0, W, H, mem, 0, g_scrollY, SRCCOPY);
    DrawScrollBar(hdc, W, H);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static bool SameState(const UiState& a, const UiState& b) {
    if (a.daemon != b.daemon || a.pid != b.pid || a.ftp != b.ftp) return false;
    if (a.ftpPort != b.ftpPort || a.adbPort != b.adbPort || a.online != b.online) return false;
    if (a.ip != b.ip || a.user != b.user || a.pass != b.pass || a.started != b.started) return false;
    if (a.mount != b.mount || a.root != b.root) return false;
    if (a.renamePhase != b.renamePhase || a.renameDrive != b.renameDrive ||
        a.renameName != b.renameName) return false;
    if (a.devices.size() != b.devices.size()) return false;
    for (size_t i = 0; i < a.devices.size(); ++i) {
        if (a.devices[i].serial != b.devices[i].serial ||
            a.devices[i].drive != b.devices[i].drive ||
            a.devices[i].model != b.devices[i].model ||
            a.devices[i].label != b.devices[i].label ||
            a.devices[i].state != b.devices[i].state) return false;
    }
    return true;
}

static DWORD g_lastLogPaint = 0;

static void UiRefresh() {
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        if (!g_busy.empty()) return;
    }
    UiState ns = CollectState();
    bool changed = !SameState(ns, g_state);
    bool logDue = (GetTickCount() - g_lastLogPaint > 15000) && (ns.logs != g_state.logs);
    g_state = ns;

    // 设备刚上线：直接覆盖本机档案；设备断开后从集合移除，重连会再次触发
    static std::set<std::string> knownSerials;
    std::set<std::string> currentSerials(ns.adbSerials.begin(), ns.adbSerials.end());
    for (auto it = knownSerials.begin(); it != knownSerials.end();) {
        if (!currentSerials.count(*it)) it = knownSerials.erase(it);
        else ++it;
    }
    for (auto& serial : ns.adbSerials) {
        if (!knownSerials.insert(serial).second) continue;
        WriteLogLine("device connected, overwrite pc profile: " + serial);
        std::thread([serial]() {
            std::string detail;
            auto r = SyncProfileToDevice(serial, true, &detail);
            WriteLogLine("auto sync " + serial + " result=" +
                         std::to_string((int)r) + " " + detail);
        }).detach();
    }

    if (changed || logDue) {
        g_lastLogPaint = GetTickCount();
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static void ApplyTitleBarTheme(HWND h) {
    BOOL dark = g_lightMode ? FALSE : TRUE;
    if (FAILED(DwmSetWindowAttribute(h, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(h, 19, &dark, sizeof(dark));
    SetWindowPos(h, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static void ActivateButton(int id, HWND h) {
    if (id == 20) {
        g_lightMode = !g_lightMode;
        ApplyTheme();
        SaveTheme();
        ApplyTitleBarTheme(h);
        ReleaseBackground();
        AppendTermLine(std::wstring(L"> 切换主题：已切换到") + (g_lightMode ? L"白天模式" : L"黑夜模式") + L"，喵~");
        AppendTermLine(L"  [说明] 只改变控制台配色并记住，不影响 FTP 和后台服务。");
        InvalidateRect(h, nullptr, TRUE);
    } else if (id == 21) {
        g_appearanceOpen = !g_appearanceOpen;
        AppendTermLine(g_appearanceOpen ? L"> 外观面板已打开，喵~" : L"> 外观面板已关闭，喵~");
        AppendTermLine(L"  [说明] 外观面板里可以换壁纸、开关壁纸、恢复默认壁纸，以及调 0–100 的玻璃透明度。");
        InvalidateRect(h, nullptr, FALSE);
    } else if (id == 30) {
        AppendTermLine(L"> 打开壁纸选择器，喵~");
        AppendTermLine(L"  [说明] 选一张图片做背景，自动按 cover 裁切，不会改动共享目录里的文件。");
        ChooseWallpaper(h);
    } else if (id == 31) {
        ResetWallpaper();
        AppendTermLine(L"> 已恢复默认渐变壁纸，喵~");
        AppendTermLine(L"  [说明] 只恢复控制台背景，原来的壁纸文件还留在 data 目录。");
    } else if (id == 34) {
        g_appearanceOpen = false;
        AppendTermLine(L"> 关闭外观面板，喵~");
        AppendTermLine(L"  [说明] 收起面板，已经保存的主题和外观设置保持不变。");
        InvalidateRect(h, nullptr, FALSE);
    } else if (id == 40) UiStartAction("one_click");
    else if (id == 50) UiStartAction("one_click");
    else if (id == 51) UiStartAction("init_config");
    else if (id == 52) UiStartAction("stop_all");
    else if (id == 53) UiStartAction("uninstall");
    else if (id >= 11 && id <= 13) {
        std::wstring v = id == 11 ? UiAddr() : (id == 12 ? U8W(g_state.user) : U8W(g_state.pass));
        UiCopy(v);
        const wchar_t* names[3] = {L"FTP 地址", L"FTP 用户名", L"FTP 密码"};
        AppendTermLine(std::wstring(L"> 复制") + names[id - 11] + L"，喵~");
        AppendTermLine(L"  [说明] 只写入系统剪贴板，不会修改配置或连接状态。");
    } else if (id == 14) {
        g_showPass = !g_showPass;
        AppendTermLine(g_showPass ? L"> FTP 密码已显示，喵~" : L"> FTP 密码已隐藏，喵~");
        AppendTermLine(L"  [说明] 只切换界面上的显示状态，密码本身没有变化。");
        InvalidateRect(h, nullptr, FALSE);
    } else if (id == 1) UiStartAction("restart");
    else if (id == 2) UiStartAction("start_ftp");
    else if (id == 3) UiStartAction("stop_ftp");
    else if (id == 4) UiStartAction("sync_pc");
    else if (id == 5) UiStartAction("backup");
    else if (id == 6) UiStartAction("open_shared");
    else if (id == 7) UiStartAction("open_logs");
    else if (id == 8) UiStartAction("quit");
}

static LRESULT CALLBACK NativeWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_hwnd = h;
            MakeUiFonts();
            RefreshComponentState();
            g_state = CollectState();
            InitTermLog();
            SetTimer(h, 1, 2000, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == 1) {
                bool clearToast = false;
                {
                    std::lock_guard<std::mutex> lk(g_uiMutex);
                    if (!g_toast.empty() && GetTickCount() - g_toastAt >= 5000) {
                        g_toast.clear();
                        clearToast = true;
                    }
                }
                if (clearToast) InvalidateRect(h, nullptr, FALSE);
                bool wasMissing = g_componentsMissing;
                RefreshComponentState();
                if (wasMissing != g_componentsMissing) InvalidateRect(h, nullptr, FALSE);
                UiRefresh();
            }
            return 0;
        case WM_APP + 7:
            g_state = CollectState();
            RefreshComponentState();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_APP + 8:
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_PAINT:
            UiPaint(h);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_ENTERSIZEMOVE:
            g_inSizeMove = true;
            g_lastResizePaint = 0;
            return 0;
        case WM_EXITSIZEMOVE:
            g_inSizeMove = false;
            ReleaseBackground();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_SIZE: {
            if (g_nameEditRow >= 0) CommitNameEdit(true);
            RECT cr;
            GetClientRect(h, &cr);
            UiClampScroll(cr.bottom);
            if (!g_inSizeMove) {
                InvalidateRect(h, nullptr, FALSE);
            } else {
                // 拖动边缘时限制到约 30fps，松手后再完整重绘
                DWORD now = GetTickCount();
                if (now - g_lastResizePaint >= 33) {
                    g_lastResizePaint = now;
                    InvalidateRect(h, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            RECT r{0, 0, UiPx(980), UiPx(560)};
            AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
            mm->ptMinTrackSize.x = r.right - r.left;
            mm->ptMinTrackSize.y = r.bottom - r.top;
            return 0;
        }
        case WM_SETCURSOR: {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (PtInRect(&g_scrollThumbRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                return TRUE;
            }
            if (PtInRect(&g_scrollTrackRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            pt.y += g_scrollY;
            if (PtInRect(&g_termResizeRect, pt) || PtInRect(&g_termScrollThumbRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                return TRUE;
            }
            if (PtInRect(&g_termScrollTrackRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            if (g_appearanceOpen && PtInRect(&g_wallpaperSwitchRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            if (g_appearanceOpen && PtInRect(&g_glassSliderRect, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            for (auto& nh : g_driveNameHits) {
                if (PtInRect(&nh.r, pt)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
            }
            for (auto& hit : g_hits) {
                if (PtInRect(&hit.r, pt)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
            }
            break;
        }
        case WM_MOUSEWHEEL: {
            if (g_nameEditRow >= 0) CommitNameEdit(true);
            POINT mp{(short)LOWORD(lp), (short)HIWORD(lp)};
            ScreenToClient(h, &mp);
            mp.y += g_scrollY;
            int termMax = TermMaxScroll();
            if (termMax > 0 && PtInRect(&g_termRect, mp)) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                g_termScroll += (delta > 0 ? 3 : -3);
                if (g_termScroll < 0) g_termScroll = 0;
                if (g_termScroll > termMax) g_termScroll = termMax;
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            RECT cr;
            GetClientRect(h, &cr);
            int maxScroll = UiMaxScroll(cr.bottom);
            if (maxScroll > 0) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                g_scrollY -= (delta / WHEEL_DELTA) * UiPx(48);
                UiClampScroll(cr.bottom);
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT raw{(short)LOWORD(lp), (short)HIWORD(lp)};
            RECT cr;
            GetClientRect(h, &cr);
            int maxScroll = UiMaxScroll(cr.bottom);
            if (maxScroll > 0) {
                if (PtInRect(&g_scrollThumbRect, raw)) {
                    g_scrollDragging = true;
                    g_scrollDragStartY = raw.y;
                    g_scrollDragStartPos = g_scrollY;
                    SetCapture(h);
                    InvalidateRect(h, nullptr, FALSE);
                    return 0;
                }
                if (PtInRect(&g_scrollTrackRect, raw)) {
                    int page = std::max(UiPx(80), (int)cr.bottom / 2);
                    g_scrollY += raw.y < g_scrollThumbRect.top ? -page : page;
                    UiClampScroll(cr.bottom);
                    g_hoverId = 0;
                    InvalidateRect(h, nullptr, FALSE);
                    return 0;
                }
            }
            POINT cpt = raw;
            cpt.y += g_scrollY;
            int termMax = TermMaxScroll();
            if (PtInRect(&g_termResizeRect, cpt)) {
                g_termResizeDragging = true;
                g_termResizeStartY = raw.y;
                g_termResizeStartH = g_termH;
                SetCapture(h);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (termMax > 0 && PtInRect(&g_termScrollThumbRect, cpt)) {
                g_termScrollDragging = true;
                g_termScrollDragStartY = raw.y;
                g_termScrollDragStartPos = g_termScroll;
                SetCapture(h);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (termMax > 0 && PtInRect(&g_termScrollTrackRect, cpt)) {
                int step = TermVisibleLines();
                if (cpt.y < g_termScrollThumbRect.top) g_termScroll += step;
                else g_termScroll -= step;
                if (g_termScroll < 0) g_termScroll = 0;
                if (g_termScroll > termMax) g_termScroll = termMax;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            POINT pt = raw;
            pt.y += g_scrollY;
            if (g_appearanceOpen && PtInRect(&g_wallpaperSwitchRect, pt)) {
                g_wallpaperEnabled = !g_wallpaperEnabled;
                SaveWallpaperEnabled();
                ReleaseBackground();
                AppendTermLine(g_wallpaperEnabled
                    ? L"> 壁纸背景已开启，喵~"
                    : L"> 壁纸背景已关闭，喵~");
                AppendTermLine(L"  [说明] 只切换控制台背景，不影响壁纸文件、FTP 和后台服务。");
                InvalidateRect(h, nullptr, TRUE);
                return 0;
            }
            if (g_appearanceOpen && PtInRect(&g_glassSliderRect, pt)) {
                g_glassSliderDragging = true;
                SetGlassFromX(pt.x);
                SetCapture(h);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_appearanceOpen && !PtInRect(&g_appearanceRect, pt)) {
                g_appearanceOpen = false;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            for (auto& nh : g_driveNameHits) {
                if (!PtInRect(&nh.r, pt)) continue;
                RECT cell = nh.r;
                cell.top -= g_scrollY;
                cell.bottom -= g_scrollY;
                StartDriveNameEdit(h, nh.index, cell);
                return 0;
            }
            g_pressedId = 0;
            for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it) {
                if (!PtInRect(&it->r, pt)) continue;
                g_pressedId = it->id;
                SetCapture(h);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            POINT raw{(short)LOWORD(lp), (short)HIWORD(lp)};
            if (g_glassSliderDragging) {
                SetGlassFromX(raw.x);
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_termResizeDragging) {
                int dh = (int)((raw.y - g_termResizeStartY) / g_scale);
                g_termH = g_termResizeStartH + dh;
                if (g_termH < 100) g_termH = 100;
                if (g_termH > 360) g_termH = 360;
                RECT cr;
                GetClientRect(h, &cr);
                UiClampScroll(cr.bottom);
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_termScrollDragging) {
                int maxScroll = TermMaxScroll();
                int thumbTravel = (g_termScrollTrackRect.bottom - g_termScrollTrackRect.top)
                                - (g_termScrollThumbRect.bottom - g_termScrollThumbRect.top);
                if (thumbTravel > 0) {
                    g_termScroll = g_termScrollDragStartPos
                                 - (raw.y - g_termScrollDragStartY) * maxScroll / thumbTravel;
                    if (g_termScroll < 0) g_termScroll = 0;
                    if (g_termScroll > maxScroll) g_termScroll = maxScroll;
                }
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_scrollDragging) {
                RECT cr;
                GetClientRect(h, &cr);
                int maxScroll = UiMaxScroll(cr.bottom);
                int thumbTravel = (g_scrollTrackRect.bottom - g_scrollTrackRect.top)
                                - (g_scrollThumbRect.bottom - g_scrollThumbRect.top);
                if (thumbTravel > 0) {
                    g_scrollY = g_scrollDragStartPos
                              + (raw.y - g_scrollDragStartY) * maxScroll / thumbTravel;
                    UiClampScroll(cr.bottom);
                }
                g_hoverId = 0;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            POINT pt = raw;
            pt.y += g_scrollY;
            int hover = 0;
            for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it) {
                if (PtInRect(&it->r, pt)) { hover = it->id; break; }
            }
            if (hover != g_hoverId) {
                g_hoverId = hover;
                InvalidateRect(h, nullptr, FALSE);
            }
            if (g_pressedId && GetCapture() == h) {
                bool inside = false;
                for (auto& hit : g_hits) {
                    if (hit.id == g_pressedId && PtInRect(&hit.r, pt)) { inside = true; break; }
                }
                if (!inside) {
                    g_pressedId = 0;
                    InvalidateRect(h, nullptr, FALSE);
                }
            }
            break;
        }
        case WM_LBUTTONUP: {
            if (g_glassSliderDragging) {
                g_glassSliderDragging = false;
                SaveGlassPercent();
                if (GetCapture() == h) ReleaseCapture();
                AppendTermLine(L"> 玻璃透明度调到 " + std::to_wstring(g_glassPercent) + L"%，喵~");
                AppendTermLine(L"  [说明] 0 是全透明，100 是不透明；只影响卡片和面板，不改变壁纸。");
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_termResizeDragging) {
                g_termResizeDragging = false;
                SaveTermHeight();
                if (GetCapture() == h) ReleaseCapture();
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_termScrollDragging) {
                g_termScrollDragging = false;
                if (GetCapture() == h) ReleaseCapture();
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (g_scrollDragging) {
                g_scrollDragging = false;
                if (GetCapture() == h) ReleaseCapture();
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
            pt.y += g_scrollY;
            int id = g_pressedId;
            g_pressedId = 0;
            if (GetCapture() == h) ReleaseCapture();
            InvalidateRect(h, nullptr, FALSE);
            if (!id) break;
            bool inside = false;
            for (auto& hit : g_hits) {
                if (hit.id == id && PtInRect(&hit.r, pt)) { inside = true; break; }
            }
            if (inside) ActivateButton(id, h);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_termResizeDragging) SaveTermHeight();
            if (g_glassSliderDragging) SaveGlassPercent();
            g_pressedId = 0;
            g_termResizeDragging = false;
            g_termScrollDragging = false;
            g_glassSliderDragging = false;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wp;
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, EditFillColor());
            if (!g_editBrush || g_editBrushLight != g_lightMode) {
                if (g_editBrush) DeleteObject(g_editBrush);
                g_editBrush = CreateSolidBrush(EditFillColor());
                g_editBrushLight = g_lightMode;
            }
            return (LRESULT)g_editBrush;
        }
        case WM_CLOSE:
            if (g_nameEditRow >= 0) CommitNameEdit(true);
            DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            KillTimer(h, 1);
            if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
            ReleaseBackground();
            g_quit = true;
            g_hwnd = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static bool CreateNativeWindow() {
    LoadTheme();
    LoadAppearance();
    LoadTermHeight();
    LoadDriveNames();
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = NativeWndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    HICON appIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    if (!appIcon) appIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIcon = appIcon;
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!wc.hIconSm) wc.hIconSm = appIcon;
    wc.hbrBackground = CreateSolidBrush(C_BG);
    wc.lpszClassName = L"AdbFpNativeWnd";
    if (!RegisterClassExW(&wc)) return false;

    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    UINT dpi = 96;
    auto getDpi = reinterpret_cast<PFN_GetDpiForWindow>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (getDpi) {
        // 先用默认 DPI 建窗，随后按窗口实际 DPI 调整
    }
    HDC screen = GetDC(nullptr);
    if (screen) { dpi = (UINT)GetDeviceCaps(screen, LOGPIXELSX); ReleaseDC(nullptr, screen); }
    g_scale = dpi / 96.0;

    // 小屏/高缩放时按工作区自适应，保证整窗放得下
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    double fitW = (work.right - work.left - 40.0) / UI_W;
    double fitH = (work.bottom - work.top - 60.0) / UI_H;
    if (fitW < g_scale) g_scale = fitW;
    if (fitH < g_scale) g_scale = fitH;
    if (g_scale < 0.75) g_scale = 0.75;
    if (g_scale > 2.0) g_scale = 2.0;

    int w = UiPx(UI_W), h = UiPx(UiLayoutH());
    int maxH = work.bottom - work.top - 60;
    if (h > maxH) h = maxH;
    RECT wr{0, 0, w, h};
    AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
    w = wr.right - wr.left;
    h = wr.bottom - wr.top;
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    HWND hwnd = CreateWindowExW(0, L"AdbFpNativeWnd", L"ADB-FTP PE Anytime",
                                WS_OVERLAPPEDWINDOW, x, y, w, h,
                                nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;
    g_hwnd = hwnd;

    ApplyTitleBarTheme(hwnd);

    ShowWindow(hwnd, SW_SHOWNORMAL);
    ShowWindow(hwnd, SW_RESTORE);
    UpdateWindow(hwnd);
    return true;
}

static void NativeMessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static int RunApp() {
    std::wstring exe = ExePath();
    g_base = ParentDir(ParentDir(exe));  // bin\anytime_console.exe -> 项目根
#ifdef CONSOLE_DEBUG
    fwprintf(stderr, L"[dbg] exe=%ls | base=%ls | cfg=%d\n", exe.c_str(), g_base.c_str(),
             (int)(GetFileAttributesW((g_base + L"\\config.ini").c_str()) != INVALID_FILE_ATTRIBUTES));
#endif

    // config.ini 缺失时不再直接退出：窗口照常打开，标题区会出现“一键使用”去补配置
    CreateDirectoryW((g_base + L"\\logs").c_str(), nullptr);
    // 单实例：已在运行就打开已有页面，避免重复监听
    HANDLE inst = CreateMutexW(nullptr, TRUE, L"Local\\ADBFP_Console");
    if (inst && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowW(L"AdbFpNativeWnd", nullptr);
        if (old) {
            ShowWindow(old, SW_RESTORE);
            SetForegroundWindow(old);
            return 0;
        }
        std::string portTxt = ReadFileBytes(g_base + L"\\data\\console_port.txt");
        portTxt = Trim(portTxt);
        std::string u = "http://127.0.0.1:" + (portTxt.empty() ? "8899" : portTxt) + "/";
        ShellExecuteW(nullptr, L"open", Utf8ToWide(u).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
    }

    g_token = MakeToken();
    WriteLogLine("控制台启动，token 已生成");

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) return 1;
    BOOL yes = TRUE;
    // Windows 下不要用 SO_REUSEADDR：它允许多个实例同时监听同一端口，
    // 旧实例异常退出后会留下僵尸监听，新实例的网页请求可能一直连到死 socket。
    setsockopt(srv, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&yes, sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    int port = 0;
    for (int p = 8899; p <= 8910; ++p) {
        addr.sin_port = htons((u_short)p);
        if (bind(srv, (sockaddr*)&addr, sizeof(addr)) == 0) { port = p; break; }
    }
    if (!port) {
        MessageBoxW(nullptr, L"8899-8910 端口都被占用了，控制台启动不了喵~", L"ADB-FTP PE Anytime", MB_ICONERROR);
        return 1;
    }
    listen(srv, 16);
    {
        std::string pt = std::to_string(port);
        HANDLE hf = CreateFileW((g_base + L"\\data\\console_port.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) { DWORD w = 0; WriteFile(hf, pt.data(), (DWORD)pt.size(), &w, nullptr); CloseHandle(hf); }
    }
    std::string url = "http://127.0.0.1:" + std::to_string(port) + "/";
    WriteLogLine("监听 " + url);

    if (!g_browserMode) {
        Gdiplus::GdiplusStartupInput gdiplusInput;
        if (Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdiplusInput, nullptr) == Gdiplus::Ok) {
            g_gdiplusReady = true;
        }
    }

    bool serverSocketClosed = false;
    if (g_browserMode) {
        // 兼容模式：用默认浏览器打开老网页控制台
        WriteLogLine("按 --browser 启动，使用浏览器打开");
        ShellExecuteW(nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ServerLoop(srv);
    } else if (!CreateNativeWindow()) {
        WriteLogLine("原生窗口创建失败，回退浏览器");
        MessageBoxW(nullptr, L"窗口创建失败，已改用浏览器打开喵~",
                    L"ADB-FTP PE Anytime", MB_ICONWARNING);
        ShellExecuteW(nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ServerLoop(srv);
    } else {
        std::thread th(ServerLoop, srv);
        NativeMessageLoop();
        g_quit = true;
        // 先关监听 socket 唤醒 select，避免关窗后还要等服务器线程超时
        closesocket(srv);
        serverSocketClosed = true;
        th.join();
    }

    if (!serverSocketClosed) closesocket(srv);
    WSACleanup();
    if (g_gdiplusReady) {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        g_gdiplusReady = false;
        g_gdiplusToken = 0;
    }
    WriteLogLine("控制台退出");
    return 0;
}

int main(int argc, char** argv) {
    typedef BOOL (WINAPI *PFN_SetDpiCtx)(HANDLE);
    auto setDpi = reinterpret_cast<PFN_SetDpiCtx>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (setDpi) setDpi((HANDLE)-4);  // PER_MONITOR_AWARE_V2

    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--browser") g_browserMode = true;
    }
    return RunApp();
}
