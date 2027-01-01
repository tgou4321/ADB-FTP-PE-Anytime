#include "common.h"

#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <chrono>

std::wstring g_rootDir;
std::wstring g_exeDir;
std::wstring g_logPath;
HANDLE g_wakeEvent = NULL;
std::atomic<bool> g_shutdownRequested{false};
std::atomic<bool> g_stopFtpRequested{false};
std::atomic<bool> g_startFtpRequested{false};
std::atomic<int> g_activeTransfers{0};
std::wstring g_pipeName = L"\\\\.\\pipe\\AdbFtpPeAnytime_Daemon_byTuGou";

static std::mutex g_logMutex;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return AcpOrUtf8ToWide(s);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

std::wstring AcpOrUtf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), NULL, 0);
    if (n > 0) {
        std::wstring w((size_t)n, L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), &w[0], n);
        return w;
    }
    n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::wstring TrimW(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) ++b;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) --e;
    return s.substr(b, e - b);
}

std::string TrimA(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::wstring ToLowerW(std::wstring s) {
    for (auto& c : s) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return s;
}

std::wstring ToUpperW(std::wstring s) {
    for (auto& c : s) if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
    return s;
}

std::string ToLowerA(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

std::string ToUpperA(std::string s) {
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    return s;
}

bool IEqualsW(const std::wstring& a, const std::wstring& b) {
    return ToLowerW(a) == ToLowerW(b);
}

bool IEqualsA(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

bool StartsWithI(const std::wstring& s, const std::wstring& prefix) {
    if (s.size() < prefix.size()) return false;
    return IEqualsW(s.substr(0, prefix.size()), prefix);
}

bool ContainsI(const std::wstring& s, const std::wstring& needle) {
    if (needle.empty()) return true;
    std::wstring a = ToLowerW(s), b = ToLowerW(needle);
    return a.find(b) != std::wstring::npos;
}

std::vector<std::wstring> SplitW(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t p = s.find(sep, start);
        if (p == std::wstring::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

std::vector<std::string> SplitLinesA(const std::string& s) {
    std::vector<std::string> out;
    if (s.empty()) return out;
    size_t start = 0;
    while (start < s.size()) {
        size_t p = s.find('\n', start);
        std::string line = (p == std::string::npos) ? s.substr(start) : s.substr(start, p - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
        if (p == std::string::npos) break;
        start = p + 1;
    }
    return out;
}

std::vector<std::wstring> SplitLinesW(const std::wstring& s) {
    std::vector<std::wstring> out;
    if (s.empty()) return out;
    size_t start = 0;
    while (start < s.size()) {
        size_t p = s.find(L'\n', start);
        std::wstring line = (p == std::wstring::npos) ? s.substr(start) : s.substr(start, p - start);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        out.push_back(line);
        if (p == std::wstring::npos) break;
        start = p + 1;
    }
    return out;
}

std::wstring JoinPathW(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    wchar_t last = a.back();
    if (last == L'\\' || last == L'/') return a + b;
    return a + L"\\" + b;
}

std::wstring QuoteArgW(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool need = false;
    for (wchar_t c : arg) {
        if (c == L' ' || c == L'\t' || c == L'"' || c == L'\n' || c == L'\r') { need = true; break; }
    }
    if (!need) return arg;
    std::wstring out = L"\"";
    int backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') { ++backslashes; continue; }
        if (c == L'"') {
            out.append((size_t)(backslashes * 2 + 1), L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            if (backslashes > 0) { out.append((size_t)backslashes, L'\\'); backslashes = 0; }
            out.push_back(c);
        }
    }
    if (backslashes > 0) out.append((size_t)(backslashes * 2), L'\\');
    out.push_back(L'"');
    return out;
}

bool FileExistsW(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExistsW(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadFileAllW(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart >= 0 && sz.QuadPart < 128LL * 1024 * 1024) {
        out.reserve((size_t)sz.QuadPart);
    }
    char buf[65536];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf, sizeof(buf), &got, NULL)) break;
        if (got == 0) break;
        out.append(buf, got);
        if (out.size() > 128u * 1024u * 1024u) break;
    }
    CloseHandle(h);
    return true;
}

bool WriteFileAllW(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t pos = 0;
    bool ok = true;
    while (pos < data.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - pos, 65536);
        DWORD wr = 0;
        if (!WriteFile(h, data.data() + pos, chunk, &wr, NULL) || wr == 0) { ok = false; break; }
        pos += wr;
    }
    CloseHandle(h);
    return ok;
}

bool AppendFileAllW(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t pos = 0;
    bool ok = true;
    while (pos < data.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - pos, 65536);
        DWORD wr = 0;
        if (!WriteFile(h, data.data() + pos, chunk, &wr, NULL) || wr == 0) { ok = false; break; }
        pos += wr;
    }
    CloseHandle(h);
    return ok;
}

bool CopyFileOverwriteW(const std::wstring& src, const std::wstring& dst) {
    return CopyFileW(src.c_str(), dst.c_str(), FALSE) != 0;
}

bool EnsureDirW(const std::wstring& path) {
    if (DirExistsW(path)) return true;
    if (CreateDirectoryW(path.c_str(), NULL)) return true;
    DWORD e = GetLastError();
    return (e == ERROR_ALREADY_EXISTS && DirExistsW(path));
}

bool EnsureDirTreeW(const std::wstring& path) {
    if (path.empty()) return false;
    if (DirExistsW(path)) return true;
    std::wstring cur;
    size_t len = path.size();
    for (size_t i = 0; i < len; ++i) {
        wchar_t c = path[i];
        cur.push_back(c);
        if ((c == L'\\' || c == L'/') && i + 1 < len) {
            if (cur.size() == 2 && cur[1] == L':') continue;
            if (cur.size() == 3 && cur[1] == L':' && (cur[2] == L'\\' || cur[2] == L'/')) continue;
            EnsureDirW(cur);
        }
    }
    return EnsureDirW(path);
}

std::wstring NowLocalStampW() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[64];
    swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d:%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

std::wstring NowUtcFtpStampW() {
    SYSTEMTIME st;
    GetSystemTime(&st);
    wchar_t buf[64];
    swprintf(buf, 64, L"%04d%02d%02d%02d%02d%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

void InitLogging(const std::wstring& rootDir) {
    std::wstring logDir = JoinPathW(rootDir, L"logs");
    EnsureDirTreeW(logDir);
    g_logPath = JoinPathW(logDir, L"daemon.log");
}

static const unsigned long long kLogMaxBytes = 2ULL * 1024ULL * 1024ULL;
static const int kLogKeepBackups = 3;

static void RotateLogIfNeededW(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return;
    ULARGE_INTEGER ul;
    ul.LowPart = fad.nFileSizeLow; ul.HighPart = fad.nFileSizeHigh;
    if (ul.QuadPart <= kLogMaxBytes) return;
    for (int i = kLogKeepBackups; i >= 1; --i) {
        std::wstring src = (i == 1) ? path : (path + L"." + std::to_wstring(i - 1));
        std::wstring dst = path + L"." + std::to_wstring(i);
        if (i == kLogKeepBackups) DeleteFileW(dst.c_str());
        MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

void LogW(const std::wstring& msg) {
    std::lock_guard<std::mutex> lk(g_logMutex);
    if (g_logPath.empty()) return;
    try {
        RotateLogIfNeededW(g_logPath);
    } catch (...) {}
    std::wstring line = L"[" + NowLocalStampW() + L"] " + msg + L"\r\n";
    AppendFileAllW(g_logPath, WideToUtf8(line));
}

void LogA(const std::string& msg) {
    LogW(Utf8ToWide(msg));
}

void LogErrorW(const std::wstring& msg) {
    LogW(L"ERROR: " + msg);
}

bool LoadConfigW(const std::wstring& path, Config& cfg) {
    std::string raw;
    if (!ReadFileAllW(path, raw)) return false;
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    for (auto line : SplitLinesA(raw)) {
        line = TrimA(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = ToUpperA(TrimA(line.substr(0, eq)));
        std::string val = TrimA(line.substr(eq + 1));
        if (key == "PORT") {
            int p = atoi(val.c_str());
            if (p >= 1 && p <= 65535) cfg.port = p;
        } else if (key == "PORT_CUSTOM") {
            cfg.portCustom = (val == "1");
        } else if (key == "FTP_PORT") {
            int p = atoi(val.c_str());
            if (p >= 1 && p <= 65535) cfg.ftpPort = p;
        } else if (key == "FTP_USER") {
            if (!val.empty()) cfg.ftpUser = val;
        } else if (key == "FTP_PASSWORD") {
            cfg.ftpPassword = val;
        } else if (key == "PASSWORD_MODE") {
            cfg.passwordModeCustom = (val == "custom");
        } else if (key == "DEVICE_SERIAL") {
            cfg.deviceSerial = Utf8ToWide(val);
        } else if (key == "DEVICE_MODEL") {
            cfg.deviceModel = Utf8ToWide(val);
        } else if (key == "DEVICE_NAME") {
            cfg.deviceName = Utf8ToWide(val);
        } else if (key == "MOUNT") {
            std::wstring m = ToUpperW(TrimW(Utf8ToWide(val)));
            if (m.size() >= 1 && m[0] >= L'A' && m[0] <= L'Z') cfg.mount = std::wstring(1, m[0]) + L":";
        } else if (key == "ROOT") {
            if (!val.empty()) cfg.root = Utf8ToWide(val);
        } else if (key == "MANAGE_ALL") {
            cfg.manageAll = (val != "0");
        } else if (key == "MANAGE_LIST") {
            cfg.manageList = Utf8ToWide(val);
        } else if (key == "ALLOW_LAN_SCAN") {
            cfg.allowLanScan = (val != "0");
        } else if (key == "LAN_SCAN_INTERVAL") {
            int n = atoi(val.c_str());
            if (n >= 60) cfg.lanScanInterval = n;
        }
    }
    if (cfg.mount.empty()) cfg.mount = L"P:";
    if (cfg.root.empty()) cfg.root = L"/sdcard";
    if (cfg.ftpUser.empty()) cfg.ftpUser = "anytime";
    return true;
}

static HANDLE CreateInheritableFileW(const std::wstring& path, DWORD access, DWORD disposition) {
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    return CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
}

CaptureResult RunCaptureW(const std::wstring& cmdLine, DWORD timeoutMs) {
    CaptureResult res;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return res;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hNul;
    si.hStdOutput = wr;
    si.hStdError = wr;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    std::vector<wchar_t> cmd(cmdLine.begin(), cmdLine.end());
    cmd.push_back(0);
    BOOL ok = CreateProcessW(NULL, cmd.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
    if (!ok) {
        CloseHandle(rd);
        return res;
    }
    res.started = true;

    ULONGLONG startTick = GetTickCount64();
    bool pipeClosed = false;
    char buf[8192];
    for (;;) {
        if (!pipeClosed) {
            for (;;) {
                DWORD avail = 0;
                if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL)) { pipeClosed = true; break; }
                if (avail == 0) break;
                DWORD got = 0;
                DWORD want = std::min<DWORD>(avail, sizeof(buf));
                if (!ReadFile(rd, buf, want, &got, NULL) || got == 0) { pipeClosed = true; break; }
                if (res.output.size() < 4u * 1024u * 1024u) res.output.append(buf, got);
            }
        }
        DWORD w = WaitForSingleObject(pi.hProcess, 15);
        if (w == WAIT_OBJECT_0) break;
        if (GetTickCount64() - startTick > timeoutMs) {
            res.timedOut = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
            break;
        }
    }
    // Final drain
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
        DWORD got = 0;
        DWORD want = std::min<DWORD>(avail, sizeof(buf));
        if (!ReadFile(rd, buf, want, &got, NULL) || got == 0) break;
        if (res.output.size() < 4u * 1024u * 1024u) res.output.append(buf, got);
    }
    CloseHandle(rd);
    DWORD ec = 1;
    GetExitCodeProcess(pi.hProcess, &ec);
    res.exitCode = ec;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}

std::wstring FindProjectAdbPath() {
    return JoinPathW(g_rootDir, L"tools\\platform-tools\\adb.exe");
}

std::wstring GetLocalIPv4String() {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return L"127.0.0.1";
    sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(80);
    inet_pton(AF_INET, "223.5.5.5", &target.sin_addr);
    std::string ip = "127.0.0.1";
    if (connect(s, (sockaddr*)&target, sizeof(target)) == 0) {
        sockaddr_in local;
        int len = sizeof(local);
        if (getsockname(s, (sockaddr*)&local, &len) == 0) {
            char buf[64];
            if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) ip = buf;
        }
    }
    closesocket(s);
    return Utf8ToWide(ip);
}

std::wstring GetLocalIpPrefix24() {
    std::wstring ipw = GetLocalIPv4String();
    std::string ip = WideToUtf8(ipw);
    if (ip.rfind("127.", 0) == 0 || ip.rfind("169.254.", 0) == 0) return L"";
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= ip.size()) {
        size_t p = ip.find('.', start);
        if (p == std::string::npos) { parts.push_back(ip.substr(start)); break; }
        parts.push_back(ip.substr(start, p - start));
        start = p + 1;
    }
    if (parts.size() != 4) return L"";
    return Utf8ToWide(parts[0] + "." + parts[1] + "." + parts[2] + ".");
}

static bool ParsePortA(const std::string& p, int& port) {
    if (p.empty() || p.size() > 5) return false;
    for (char c : p) if (c < '0' || c > '9') return false;
    int n = atoi(p.c_str());
    if (n < 1 || n > 65535) return false;
    port = n;
    return true;
}

bool TcpOpenA(const std::string& host, int port, int timeoutMs) {
    if (host.empty() || port < 1 || port > 65535) return false;
    addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = NULL;
    if (getaddrinfo(host.c_str(), NULL, &hints, &res) != 0 || !res) return false;
    sockaddr_in addr;
    memcpy(&addr, res->ai_addr, sizeof(sockaddr_in));
    addr.sin_port = htons((u_short)port);
    freeaddrinfo(res);

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    int rc = connect(s, (sockaddr*)&addr, sizeof(addr));
    bool ok = false;
    if (rc == 0) {
        ok = true;
    } else if (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINPROGRESS) {
        fd_set wfds, efds;
        FD_ZERO(&wfds); FD_ZERO(&efds);
        FD_SET(s, &wfds); FD_SET(s, &efds);
        timeval tv;
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        int sel = select(0, NULL, &wfds, &efds, &tv);
        if (sel > 0 && FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds)) {
            int err = 0;
            int optlen = sizeof(err);
            getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &optlen);
            ok = (err == 0);
        }
    }
    closesocket(s);
    return ok;
}

bool TcpOpenW(const std::wstring& host, int port, int timeoutMs) {
    return TcpOpenA(WideToUtf8(host), port, timeoutMs);
}

std::vector<std::string> ScanLanHosts(int port, int timeoutMs) {
    std::vector<std::string> result;
    std::wstring prefixW = GetLocalIpPrefix24();
    if (prefixW.empty()) return result;
    std::string prefix = WideToUtf8(prefixW);
    std::vector<SOCKET> socks;
    std::vector<WSAPOLLFD> fds;
    std::vector<std::string> ips;
    socks.reserve(253); fds.reserve(253); ips.reserve(253);
    for (int i = 2; i <= 254; ++i) {
        std::string ip = prefix + std::to_string(i);
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)port);
        inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);
        int rc = connect(s, (sockaddr*)&addr, sizeof(addr));
        if (rc != 0) {
            int e = WSAGetLastError();
            if (e != WSAEWOULDBLOCK && e != WSAEINPROGRESS) { closesocket(s); continue; }
        }
        WSAPOLLFD pfd;
        pfd.fd = s;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        socks.push_back(s);
        fds.push_back(pfd);
        ips.push_back(ip);
    }
    if (!fds.empty()) {
        int n = WSAPoll(fds.data(), (ULONG)fds.size(), timeoutMs);
        if (n > 0) {
            for (size_t i = 0; i < fds.size(); ++i) {
                if (fds[i].revents & (POLLOUT | POLLWRNORM)) {
                    int err = 0;
                    int optlen = sizeof(err);
                    getsockopt(fds[i].fd, SOL_SOCKET, SO_ERROR, (char*)&err, &optlen);
                    if (err == 0) result.push_back(ips[i]);
                }
            }
        }
    }
    for (SOCKET s : socks) closesocket(s);
    return result;
}

void NotifyDriveChange(const std::wstring& driveRoot, bool added) {
    std::thread([driveRoot, added]() {
        int rounds = added ? 3 : 1;
        for (int r = 0; r < rounds; ++r) {
            if (added) {
                SHChangeNotify(SHCNE_DRIVEREMOVED, (UINT)5, driveRoot.c_str(), NULL);
                Sleep(150);
                SHChangeNotify(SHCNE_DRIVEADD, (UINT)5, driveRoot.c_str(), NULL);
            } else {
                SHChangeNotify(SHCNE_DRIVEREMOVED, (UINT)5, driveRoot.c_str(), NULL);
            }
            SHChangeNotify(SHCNE_UPDATEDIR, (UINT)5, driveRoot.c_str(), NULL);
            SHChangeNotify(SHCNE_UPDATEITEM, (UINT)5, driveRoot.c_str(), NULL);
            if (r + 1 < rounds) Sleep(800);
        }
    }).detach();
}

std::wstring BashSafeKey(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'_' || c == L'-') {
            out.push_back(c);
        } else {
            out.push_back(L'_');
        }
    }
    if (out.empty()) out = L"device";
    if (out.size() > 70) out = out.substr(0, 70);
    return out;
}

bool ValidIpv4A(const std::string& s) {
    int parts = 0;
    size_t start = 0;
    while (start <= s.size() && parts < 5) {
        size_t p = s.find('.', start);
        std::string seg = (p == std::string::npos) ? s.substr(start) : s.substr(start, p - start);
        if (seg.empty() || seg.size() > 3) return false;
        for (char c : seg) if (c < '0' || c > '9') return false;
        int v = atoi(seg.c_str());
        if (v < 0 || v > 255) return false;
        ++parts;
        if (p == std::string::npos) break;
        start = p + 1;
    }
    return parts == 4;
}

bool ParseHostPortA(const std::string& s, std::string& host, int& port) {
    size_t p = s.rfind(':');
    if (p == std::string::npos || p == 0 || p + 1 >= s.size()) return false;
    host = s.substr(0, p);
    if (!ParsePortA(s.substr(p + 1), port)) return false;
    if (host.find(' ') != std::string::npos || host.find('\t') != std::string::npos) return false;
    return true;
}