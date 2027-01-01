#include "ftp_server.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>

namespace {

struct ActiveTransferGuard {
    ActiveTransferGuard() { g_activeTransfers.fetch_add(1); }
    ~ActiveTransferGuard() { g_activeTransfers.fetch_sub(1); }
};

bool SendAll(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int chunk = (int)std::min<size_t>(len - sent, 65536);
        int n = send(s, data + sent, chunk, 0);
        if (n <= 0) return false;
        sent += (size_t)n;
    }
    return true;
}

std::string TrimAscii(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string EscapeFtpQuotes(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"') out.push_back('"');
        out.push_back(c);
    }
    return out;
}

const char* MonthName(int m) {
    static const char* names[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    if (m < 1 || m > 12) return "Jan";
    return names[m - 1];
}

void CloseSock(SOCKET& s) {
    if (s != INVALID_SOCKET) {
        closesocket(s);
        s = INVALID_SOCKET;
    }
}

void NoInherit(SOCKET s) {
    if (s != INVALID_SOCKET) {
        SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
    }
}

std::vector<std::string> SplitPipeLine(const std::string& line) {
    std::vector<std::string> parts;
    size_t p = 0;
    while (p <= line.size()) {
        size_t q = line.find('|', p);
        if (q == std::string::npos) {
            parts.push_back(line.substr(p));
            break;
        }
        parts.push_back(line.substr(p, q - p));
        p = q + 1;
    }
    return parts;
}

struct MountedDeviceInfo {
    std::string serial;
    std::string drive;
    std::string model;
    std::string state;
    std::string ip;
};

std::wstring SanitizeLinkPart(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c < 32 || c == L'\\' || c == L'/' || c == L':' || c == L'*' ||
            c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') {
            out.push_back(L'_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.size() > 36) out.resize(36);
    return out;
}

std::wstring FriendlyDeviceName(const MountedDeviceInfo& d) {
    std::wstring model = Utf8ToWide(d.model);
    if (!model.empty()) return SanitizeLinkPart(model);
    return SanitizeLinkPart(Utf8ToWide(d.serial));
}

std::wstring DeviceLinkName(const MountedDeviceInfo& d) {
    std::wstring friendly = FriendlyDeviceName(d);
    if (friendly.empty()) friendly = L"安卓设备";
    wchar_t letter = (d.drive.size() >= 1) ? (wchar_t)toupper((unsigned char)d.drive[0]) : L'?';
    return L"设备_" + friendly + L"_" + letter + L"盘";
}

std::vector<MountedDeviceInfo> LoadMountedDevices(const std::wstring& dataDir) {
    std::map<std::string, std::string> ipByKey;
    std::string children;
    if (ReadFileAllW(JoinPathW(dataDir, L"children.ini"), children)) {
        for (const auto& raw : SplitLinesA(children)) {
            std::string line = TrimAscii(raw);
            if (line.empty() || line[0] == '#') continue;
            auto parts = SplitPipeLine(line);
            if (parts.size() < 4) continue;
            std::string key = ToLowerA(TrimAscii(parts[0]));
            std::string ep = TrimAscii(parts[3]);
            if (!key.empty() && !ep.empty()) ipByKey[key] = ep;
        }
    }

    std::vector<MountedDeviceInfo> out;
    std::string status;
    if (!ReadFileAllW(JoinPathW(dataDir, L"mounts_status.txt"), status)) return out;
    for (const auto& raw : SplitLinesA(status)) {
        std::string line = TrimAscii(raw);
        if (line.empty()) continue;
        auto parts = SplitPipeLine(line);
        if (parts.size() < 4) continue;
        MountedDeviceInfo d;
        d.serial = TrimAscii(parts[0]);
        d.drive = TrimAscii(parts[1]);
        d.model = TrimAscii(parts[2]);
        d.state = TrimAscii(parts[3]);
        if (d.state != "mounted") continue;
        if (d.drive.size() < 2 || d.drive[1] != ':' ||
            !isalpha((unsigned char)d.drive[0])) continue;
        auto it = ipByKey.find(ToLowerA(d.serial));
        if (it != ipByKey.end()) {
            const std::string& ep = it->second;
            size_t c = ep.find(':');
            d.ip = (c == std::string::npos) ? ep : ep.substr(0, c);
        }
        out.push_back(d);
    }
    return out;
}

std::string PeerIpText(SOCKET s) {
    sockaddr_in addr{};
    int len = (int)sizeof(addr);
    if (getpeername(s, (sockaddr*)&addr, &len) != 0) return std::string();
    char ip[INET_ADDRSTRLEN] = {0};
    if (!inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip))) return std::string();
    return std::string(ip);
}

std::set<std::wstring> HiddenLinkNamesForPeer(const std::wstring& dataDir, const std::string& peer) {
    std::set<std::wstring> hidden;
    std::string ip = peer;
    if (ip.rfind("::ffff:", 0) == 0) ip = ip.substr(7);
    if (ip.empty() || ip == "127.0.0.1" || ip == "::1") return hidden;
    for (const auto& d : LoadMountedDevices(dataDir)) {
        if (!d.ip.empty() && d.ip == ip) hidden.insert(DeviceLinkName(d));
    }
    return hidden;
}

class FtpSession {
public:
    FtpSession(SOCKET ctrl, const FtpServer* server, const std::wstring& sharedRoot,
               const std::wstring& dataDir, const std::set<std::wstring>& hiddenLinks)
        : ctrl_(ctrl), server_(server), sharedRoot_(sharedRoot), dataDir_(dataDir), hiddenLinks_(hiddenLinks) {}
    ~FtpSession() { ResetData(); }

    void Run() {
        SendLine(220, "ADB-FTP PE Anytime PC-FTP ready");
        std::string line;
        while (ReadLine(line)) {
            if (line.empty()) continue;
            std::string cmd, arg;
            ParseLine(line, cmd, arg);
            if (!Handle(cmd, arg)) break;
        }
        ResetData();
    }

private:
    SOCKET ctrl_;
    const FtpServer* server_;
    std::wstring sharedRoot_;
    std::wstring dataDir_;
    std::set<std::wstring> hiddenLinks_;
    std::wstring cwdW_ = L"/";
    std::string inBuf_;
    bool userSeen_ = false;
    bool loggedIn_ = false;
    std::string pendingUser_;
    bool passive_ = false;
    bool active_ = false;
    SOCKET dataListen_ = INVALID_SOCKET;
    sockaddr_in activeAddr_{};
    unsigned long long restOffset_ = 0;
    std::wstring renameFromReal_;
    std::wstring renameFromVirt_;

    void ResetData() {
        CloseSock(dataListen_);
        passive_ = false;
        active_ = false;
    }

    bool SendRaw(const std::string& s) {
        return SendAll(ctrl_, s.data(), s.size());
    }

    bool SendLine(int code, const std::string& text) {
        std::string s = std::to_string(code) + " " + text + "\r\n";
        return SendRaw(s);
    }

    void ParseLine(const std::string& line, std::string& cmd, std::string& arg) {
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
        cmd = ToUpperA(line.substr(start, i - start));
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        arg = TrimAscii(line.substr(i));
    }

    bool ReadLine(std::string& line) {
        for (;;) {
            size_t pos = inBuf_.find('\n');
            if (pos != std::string::npos) {
                line = inBuf_.substr(0, pos);
                inBuf_.erase(0, pos + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return true;
            }
            if (inBuf_.size() > 65536) return false;
            char buf[2048];
            int n = recv(ctrl_, buf, sizeof(buf), 0);
            if (n <= 0) return false;
            inBuf_.append(buf, (size_t)n);
        }
    }

    bool IsHiddenVirtualPath(const std::wstring& virt) const {
        if (hiddenLinks_.empty() || virt.empty() || virt == L"/") return false;
        size_t i = (virt[0] == L'/') ? 1 : 0;
        size_t j = virt.find(L'/', i);
        std::wstring first = virt.substr(i, (j == std::wstring::npos) ? std::wstring::npos : j - i);
        for (const auto& name : hiddenLinks_) {
            if (IEqualsW(name, first)) return true;
        }
        return false;
    }

    bool ResolvePath(const std::string& arg, std::wstring& real, std::wstring& virt) {
        std::wstring warg = AcpOrUtf8ToWide(arg);
        std::wstring combined;
        if (warg.empty()) {
            combined = cwdW_;
        } else if (warg[0] == L'/' || warg[0] == L'\\') {
            combined = warg;
        } else {
            combined = (cwdW_ == L"/") ? (L"/" + warg) : (cwdW_ + L"/" + warg);
        }
        for (auto& c : combined) if (c == L'\\') c = L'/';
        std::vector<std::wstring> comps;
        size_t i = 0;
        while (i < combined.size()) {
            while (i < combined.size() && combined[i] == L'/') ++i;
            if (i >= combined.size()) break;
            size_t j = i;
            while (j < combined.size() && combined[j] != L'/') ++j;
            std::wstring comp = combined.substr(i, j - i);
            i = j;
            if (comp == L".") continue;
            if (comp == L"..") {
                if (!comps.empty()) comps.pop_back();
                continue;
            }
            if (comp.find(L':') != std::wstring::npos) return false;
            comps.push_back(comp);
        }
        virt = L"/";
        for (size_t k = 0; k < comps.size(); ++k) {
            if (k > 0) virt += L"/";
            virt += comps[k];
        }
        if (IsHiddenVirtualPath(virt)) return false;
        real = sharedRoot_;
        if (!comps.empty()) {
            // 设备目录是虚拟入口：直接映射到手机挂载的盘符，避免 junction 不支持网络盘
            for (const auto& d : LoadMountedDevices(dataDir_)) {
                std::wstring name = DeviceLinkName(d);
                if (!name.empty() && IEqualsW(name, comps[0])) {
                    real = Utf8ToWide(d.drive) + L"\\";
                    for (size_t k = 1; k < comps.size(); ++k) real = JoinPathW(real, comps[k]);
                    return true;
                }
            }
        }
        for (const auto& comp : comps) real = JoinPathW(real, comp);
        return true;
    }

    static DWORD GetAttrs(const std::wstring& path) {
        return GetFileAttributesW(path.c_str());
    }

    static bool ExistsAttrs(DWORD a) {
        return a != INVALID_FILE_ATTRIBUTES;
    }

    static bool IsDirAttrs(DWORD a) {
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
    }

    SOCKET OpenDataConnection() {
        if (passive_ && dataListen_ != INVALID_SOCKET) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(dataListen_, &rfds);
            timeval tv;
            tv.tv_sec = 30;
            tv.tv_usec = 0;
            int sel = select(0, &rfds, NULL, NULL, &tv);
            SOCKET d = INVALID_SOCKET;
            if (sel > 0 && FD_ISSET(dataListen_, &rfds)) {
                d = accept(dataListen_, NULL, NULL);
                NoInherit(d);
            }
            CloseSock(dataListen_);
            passive_ = false;
            if (d != INVALID_SOCKET) {
                u_long blocking = 0;
                ioctlsocket(d, FIONBIO, &blocking);
                DWORD to = 120000;
                setsockopt(d, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
                setsockopt(d, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
            }
            return d;
        }
        if (active_) {
            active_ = false;
            SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) return INVALID_SOCKET;
            NoInherit(s);
            u_long nb = 1;
            ioctlsocket(s, FIONBIO, &nb);
            int rc = connect(s, (sockaddr*)&activeAddr_, sizeof(activeAddr_));
            bool ok = false;
            if (rc == 0) {
                ok = true;
            } else {
                int e = WSAGetLastError();
                if (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS) {
                    fd_set wfds, efds;
                    FD_ZERO(&wfds); FD_ZERO(&efds);
                    FD_SET(s, &wfds); FD_SET(s, &efds);
                    timeval tv;
                    tv.tv_sec = 15;
                    tv.tv_usec = 0;
                    int sel = select(0, NULL, &wfds, &efds, &tv);
                    if (sel > 0 && FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds)) {
                        int err = 0, optlen = sizeof(err);
                        getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &optlen);
                        ok = (err == 0);
                    }
                }
            }
            if (!ok) { closesocket(s); return INVALID_SOCKET; }
            nb = 0;
            ioctlsocket(s, FIONBIO, &nb);
            DWORD to = 120000;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
            return s;
        }
        return INVALID_SOCKET;
    }

    bool PreparePassive(int& outPort) {
        ResetData();
        SOCKET s = INVALID_SOCKET;
        for (int attempt = 0; attempt < 12; ++attempt) {
            SOCKET cand = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (cand == INVALID_SOCKET) return false;
            NoInherit(cand);
            BOOL ex = TRUE;
            setsockopt(cand, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&ex, sizeof(ex));
            sockaddr_in addr;
            memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            int tryPort = (attempt < 10) ? (60000 + attempt) : 0;
            addr.sin_port = htons((u_short)tryPort);
            if (bind(cand, (sockaddr*)&addr, sizeof(addr)) == 0 && listen(cand, 1) == 0) {
                sockaddr_in bound;
                int blen = sizeof(bound);
                if (getsockname(cand, (sockaddr*)&bound, &blen) == 0) {
                    outPort = ntohs(bound.sin_port);
                    dataListen_ = cand;
                    passive_ = true;
                    active_ = false;
                    return outPort > 0;
                }
            }
            closesocket(cand);
        }
        return false;
    }

    void GetControlLocalIp(std::string& ip) {
        ip = "127.0.0.1";
        sockaddr_in local;
        int len = sizeof(local);
        if (getsockname(ctrl_, (sockaddr*)&local, &len) == 0) {
            char buf[64];
            if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) ip = buf;
        }
        if (ip == "0.0.0.0") ip = "127.0.0.1";
    }

    std::string FormatListLine(const WIN32_FIND_DATAW& fd) {
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        char perms[11];
        perms[0] = isDir ? 'd' : '-';
        perms[1] = 'r'; perms[2] = 'w'; perms[3] = 'x';
        perms[4] = 'r'; perms[5] = '-'; perms[6] = '-';
        perms[7] = 'r'; perms[8] = '-'; perms[9] = '-';
        perms[10] = 0;
        ULARGE_INTEGER ul;
        ul.LowPart = fd.nFileSizeLow;
        ul.HighPart = fd.nFileSizeHigh;
        unsigned long long size = isDir ? 0ULL : ul.QuadPart;
        FILETIME localFt;
        FileTimeToLocalFileTime(&fd.ftLastWriteTime, &localFt);
        SYSTEMTIME st;
        FileTimeToSystemTime(&localFt, &st);
        char prefix[192];
        snprintf(prefix, sizeof(prefix), "%s 1 owner group %10llu %s %02d %02d:%02d ",
                 perms, size, MonthName(st.wMonth), st.wDay, st.wHour, st.wMinute);
        std::string line = prefix;
        line += WideToUtf8(fd.cFileName);
        line += "\r\n";
        return line;
    }

    std::string FormatMlsdLine(const WIN32_FIND_DATAW& fd) {
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        ULARGE_INTEGER ul;
        ul.LowPart = fd.nFileSizeLow;
        ul.HighPart = fd.nFileSizeHigh;
        FILETIME utcFt;
        LocalFileTimeToFileTime(&fd.ftLastWriteTime, &utcFt);
        SYSTEMTIME st;
        FileTimeToSystemTime(&utcFt, &st);
        char meta[192];
        if (isDir) {
            snprintf(meta, sizeof(meta), "type=dir;modify=%04d%02d%02d%02d%02d%02d; ",
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        } else {
            snprintf(meta, sizeof(meta), "type=file;size=%llu;modify=%04d%02d%02d%02d%02d%02d; ",
                     (unsigned long long)ul.QuadPart,
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        }
        std::string line = meta;
        line += WideToUtf8(fd.cFileName);
        line += "\r\n";
        return line;
    }

    bool BuildListing(const std::string& pathArg, int mode, std::string& out) {
        out.clear();
        std::wstring real, virt;
        if (!ResolvePath(pathArg, real, virt)) return false;
        DWORD attrs = GetAttrs(real);
        if (!ExistsAttrs(attrs)) return false;
        std::wstring pattern = IsDirAttrs(attrs) ? JoinPathW(real, L"*") : real;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return false;
        std::vector<std::wstring> listedNames;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (virt == L"/") {
                bool hidden = false;
                for (const auto& name : hiddenLinks_) {
                    if (IEqualsW(name, fd.cFileName)) { hidden = true; break; }
                }
                if (hidden) continue;
            }
            listedNames.push_back(fd.cFileName);
            if (mode == 0) {
                out += FormatListLine(fd);
            } else if (mode == 1) {
                out += WideToUtf8(fd.cFileName);
                out += "\r\n";
            } else {
                out += FormatMlsdLine(fd);
            }
            if (out.size() > 16u * 1024u * 1024u) break;
        } while (FindNextFileW(h, &fd));
        FindClose(h);

        // FTP 根目录补充“设备_xxx”虚拟目录，不依赖 junction，兼容网络盘挂载
        if (virt == L"/" && IsDirAttrs(attrs)) {
            SYSTEMTIME now;
            GetLocalTime(&now);
            FILETIME localFt, utcFt;
            SystemTimeToFileTime(&now, &localFt);
            LocalFileTimeToFileTime(&localFt, &utcFt);
            for (const auto& d : LoadMountedDevices(dataDir_)) {
                std::wstring name = DeviceLinkName(d);
                if (name.empty()) continue;
                bool skip = false;
                for (const auto& n : hiddenLinks_) {
                    if (IEqualsW(n, name)) { skip = true; break; }
                }
                for (const auto& n : listedNames) {
                    if (IEqualsW(n, name)) { skip = true; break; }
                }
                if (skip) continue;
                WIN32_FIND_DATAW vfd{};
                vfd.dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY;
                vfd.ftLastWriteTime = utcFt;
                wcsncpy_s(vfd.cFileName, name.c_str(), _TRUNCATE);
                if (mode == 0) {
                    out += FormatListLine(vfd);
                } else if (mode == 1) {
                    out += WideToUtf8(name);
                    out += "\r\n";
                } else {
                    out += FormatMlsdLine(vfd);
                }
            }
        }
        return true;
    }

    bool TransferOut(const std::string& payload, const std::string& okMsg) {
        SendLine(150, "Opening data connection");
        SOCKET d = OpenDataConnection();
        if (d == INVALID_SOCKET) {
            SendLine(425, "Cannot open data connection");
            return false;
        }
        ActiveTransferGuard transferGuard;
        bool ok = SendAll(d, payload.data(), payload.size());
        shutdown(d, SD_SEND);
        closesocket(d);
        if (ok) SendLine(226, okMsg);
        else SendLine(426, "Connection closed; transfer aborted");
        return ok;
    }

    bool Handle(const std::string& cmd, const std::string& arg) {
        if (cmd == "USER") {
            pendingUser_ = arg;
            userSeen_ = true;
            loggedIn_ = false;
            SendLine(331, "Password required");
            return true;
        }
        if (cmd == "PASS") {
            if (!userSeen_) { SendLine(503, "Login with USER first"); return true; }
            if (!server_->Authenticate(pendingUser_, arg)) {
                LogA("FTP login failed for user " + pendingUser_);
                SendLine(530, "Login incorrect");
                return true;
            }
            loggedIn_ = true;
            SendLine(230, "Login successful");
            return true;
        }
        if (cmd == "QUIT") { SendLine(221, "Goodbye"); return false; }
        if (cmd == "NOOP") { SendLine(200, "OK"); return true; }
        if (cmd == "FEAT") {
            SendRaw("211-Features:\r\n UTF8\r\n PASV\r\n EPSV\r\n SIZE\r\n MDTM\r\n REST STREAM\r\n MLST type*;size*;modify*;\r\n MLSD\r\n211 End\r\n");
            return true;
        }
        if (cmd == "OPTS") {
            if (ToUpperA(arg).find("UTF8") != std::string::npos) SendLine(200, "Always in UTF8 mode");
            else SendLine(501, "Option not understood");
            return true;
        }
        if (cmd == "SYST") { SendLine(215, "UNIX Type: L8"); return true; }
        if (cmd == "CLNT") { SendLine(200, "OK"); return true; }
        if (cmd == "HELP") { SendLine(214, "Commands supported"); return true; }
        if (cmd == "ABOR") { ResetData(); SendLine(226, "Abort successful"); return true; }

        if (!loggedIn_) {
            SendLine(530, "Not logged in");
            return true;
        }

        if (cmd == "TYPE") { SendLine(200, "Type set"); return true; }
        if (cmd == "MODE" || cmd == "STRU") { SendLine(200, "OK"); return true; }
        if (cmd == "PWD" || cmd == "XPWD") {
            std::string v = WideToUtf8(cwdW_);
            SendLine(257, "\"" + EscapeFtpQuotes(v) + "\" is current directory");
            return true;
        }
        if (cmd == "CWD" || cmd == "XCWD") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt) || !IsDirAttrs(GetAttrs(real))) {
                SendLine(550, "Failed to change directory");
                return true;
            }
            cwdW_ = virt;
            SendLine(250, "Directory successfully changed");
            return true;
        }
        if (cmd == "CDUP" || cmd == "XCUP") {
            std::wstring real, virt;
            ResolvePath("..", real, virt);
            cwdW_ = virt;
            SendLine(250, "Directory successfully changed");
            return true;
        }
        if (cmd == "PASV") {
            int p = 0;
            if (!PreparePassive(p)) { SendLine(425, "Cannot enter passive mode"); return true; }
            std::string ip;
            GetControlLocalIp(ip);
            std::vector<std::string> parts;
            size_t st = 0;
            while (st <= ip.size()) {
                size_t q = ip.find('.', st);
                if (q == std::string::npos) { parts.push_back(ip.substr(st)); break; }
                parts.push_back(ip.substr(st, q - st));
                st = q + 1;
            }
            while (parts.size() < 4) parts.push_back("0");
            std::string reply = "Entering Passive Mode (" + parts[0] + "," + parts[1] + "," + parts[2] + "," + parts[3] + "," +
                                std::to_string(p / 256) + "," + std::to_string(p % 256) + ")";
            SendLine(227, reply);
            return true;
        }
        if (cmd == "EPSV") {
            int p = 0;
            if (!PreparePassive(p)) { SendLine(425, "Cannot enter passive mode"); return true; }
            SendLine(229, "Entering Extended Passive Mode (|||" + std::to_string(p) + "|)");
            return true;
        }
        if (cmd == "PORT") {
            std::vector<int> nums;
            size_t st = 0;
            bool bad = false;
            while (st <= arg.size()) {
                size_t q = arg.find(',', st);
                std::string tok = (q == std::string::npos) ? arg.substr(st) : arg.substr(st, q - st);
                tok = TrimAscii(tok);
                if (tok.empty()) { bad = true; break; }
                for (char c : tok) if (!isdigit((unsigned char)c)) { bad = true; break; }
                if (bad) break;
                int v = atoi(tok.c_str());
                if (v < 0 || v > 255) { bad = true; break; }
                nums.push_back(v);
                if (q == std::string::npos) break;
                st = q + 1;
            }
            if (bad || nums.size() != 6) { SendLine(501, "Bad PORT command"); return true; }
            ResetData();
            activeAddr_ = sockaddr_in{};
            activeAddr_.sin_family = AF_INET;
            unsigned char* ipb = (unsigned char*)&activeAddr_.sin_addr.s_addr;
            ipb[0] = (unsigned char)nums[0]; ipb[1] = (unsigned char)nums[1];
            ipb[2] = (unsigned char)nums[2]; ipb[3] = (unsigned char)nums[3];
            activeAddr_.sin_port = htons((u_short)(nums[4] * 256 + nums[5]));
            active_ = true;
            SendLine(200, "PORT command successful");
            return true;
        }
        if (cmd == "EPRT") {
            if (arg.size() < 5) { SendLine(501, "Bad EPRT command"); return true; }
            char delim = arg[0];
            std::vector<std::string> parts;
            size_t st = 1;
            while (st < arg.size()) {
                size_t q = arg.find(delim, st);
                if (q == std::string::npos) break;
                parts.push_back(arg.substr(st, q - st));
                st = q + 1;
            }
            if (parts.size() < 3 || parts[0] != "1") { SendLine(522, "Use EPRT |1|ip|port|"); return true; }
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            if (inet_pton(AF_INET, parts[1].c_str(), &addr.sin_addr) != 1) { SendLine(501, "Bad EPRT address"); return true; }
            int p = atoi(parts[2].c_str());
            if (p < 1 || p > 65535) { SendLine(501, "Bad EPRT port"); return true; }
            addr.sin_port = htons((u_short)p);
            ResetData();
            activeAddr_ = addr;
            active_ = true;
            SendLine(200, "EPRT command successful");
            return true;
        }
        if (cmd == "REST") {
            bool digits = !arg.empty();
            for (char c : arg) if (!isdigit((unsigned char)c)) { digits = false; break; }
            if (!digits) { SendLine(501, "Bad REST argument"); return true; }
            restOffset_ = _strtoui64(arg.c_str(), NULL, 10);
            SendLine(350, "Restarting at " + std::to_string(restOffset_) + ". Send STORE or RETRIEVE");
            return true;
        }
        if (cmd == "SIZE") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "File unavailable"); return true; }
            WIN32_FILE_ATTRIBUTE_DATA fad;
            if (!GetFileAttributesExW(real.c_str(), GetFileExInfoStandard, &fad) || (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                SendLine(550, "File unavailable");
                return true;
            }
            ULARGE_INTEGER ul; ul.LowPart = fad.nFileSizeLow; ul.HighPart = fad.nFileSizeHigh;
            SendLine(213, std::to_string(ul.QuadPart));
            return true;
        }
        if (cmd == "MDTM") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "File unavailable"); return true; }
            WIN32_FILE_ATTRIBUTE_DATA fad;
            if (!GetFileAttributesExW(real.c_str(), GetFileExInfoStandard, &fad)) { SendLine(550, "File unavailable"); return true; }
            FILETIME utc;
            LocalFileTimeToFileTime(&fad.ftLastWriteTime, &utc);
            SYSTEMTIME st;
            FileTimeToSystemTime(&utc, &st);
            char buf[32];
            snprintf(buf, sizeof(buf), "%04d%02d%02d%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            SendLine(213, buf);
            return true;
        }
        if (cmd == "LIST" || cmd == "NLST" || cmd == "MLSD") {
            std::string p = arg;
            for (;;) {
                p = TrimAscii(p);
                if (!p.empty() && p[0] == '-') {
                    size_t sp = p.find(' ');
                    if (sp == std::string::npos) { p.clear(); break; }
                    p = p.substr(sp + 1);
                } else break;
            }
            int mode = (cmd == "LIST") ? 0 : (cmd == "NLST" ? 1 : 2);
            std::string listing;
            if (!BuildListing(p, mode, listing)) { SendLine(550, "Path unavailable"); return true; }
            TransferOut(listing, "Directory send OK");
            return true;
        }
        if (cmd == "MLST") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "Path unavailable"); return true; }
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW(real.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) { SendLine(550, "Path unavailable"); return true; }
            FindClose(h);
            std::string meta = FormatMlsdLine(fd);
            // Remove trailing CRLF, strip filename portion after '; '
            size_t sep = meta.find("; ");
            std::string attrsPart = (sep == std::string::npos) ? meta : meta.substr(0, sep + 2);
            std::string v = WideToUtf8(virt);
            SendRaw("250-Listing " + v + "\r\n " + attrsPart + v + "\r\n250 End\r\n");
            return true;
        }
        if (cmd == "RETR") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "File unavailable"); return true; }
            DWORD attrs = GetAttrs(real);
            if (!ExistsAttrs(attrs) || IsDirAttrs(attrs)) { SendLine(550, "File unavailable"); return true; }
            HANDLE h = CreateFileW(real.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h == INVALID_HANDLE_VALUE) { SendLine(550, "File unavailable"); return true; }
            if (restOffset_ > 0) {
                LARGE_INTEGER li; li.QuadPart = (LONGLONG)restOffset_;
                SetFilePointerEx(h, li, NULL, FILE_BEGIN);
            }
            SendLine(150, "Opening binary mode data connection");
            SOCKET d = OpenDataConnection();
            if (d == INVALID_SOCKET) {
                CloseHandle(h);
                SendLine(425, "Cannot open data connection");
                restOffset_ = 0;
                return true;
            }
            ActiveTransferGuard transferGuard;
            bool ok = true;
            char buf[65536];
            for (;;) {
                DWORD got = 0;
                if (!ReadFile(h, buf, sizeof(buf), &got, NULL) || got == 0) break;
                if (!SendAll(d, buf, got)) { ok = false; break; }
            }
            shutdown(d, SD_SEND);
            closesocket(d);
            CloseHandle(h);
            restOffset_ = 0;
            if (ok) SendLine(226, "Transfer complete");
            else SendLine(426, "Connection closed; transfer aborted");
            return true;
        }
        if (cmd == "STOR" || cmd == "APPE") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "Invalid path"); return true; }
            DWORD attrs = GetAttrs(real);
            if (IsDirAttrs(attrs)) { SendLine(550, "Target is a directory"); return true; }
            bool append = (cmd == "APPE");
            DWORD disp = (append || restOffset_ > 0) ? OPEN_ALWAYS : CREATE_ALWAYS;
            HANDLE h = CreateFileW(real.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h == INVALID_HANDLE_VALUE) { SendLine(550, "Could not create file"); return true; }
            if (append) {
                LARGE_INTEGER li; li.QuadPart = 0;
                SetFilePointerEx(h, li, NULL, FILE_END);
            } else if (restOffset_ > 0) {
                LARGE_INTEGER li; li.QuadPart = (LONGLONG)restOffset_;
                SetFilePointerEx(h, li, NULL, FILE_BEGIN);
            }
            SendLine(150, "Opening data connection");
            SOCKET d = OpenDataConnection();
            if (d == INVALID_SOCKET) {
                CloseHandle(h);
                SendLine(425, "Cannot open data connection");
                restOffset_ = 0;
                return true;
            }
            ActiveTransferGuard transferGuard;
            bool ok = true;
            char buf[65536];
            for (;;) {
                int n = recv(d, buf, sizeof(buf), 0);
                if (n == 0) break;
                if (n < 0) { ok = false; break; }
                DWORD written = 0;
                if (!WriteFile(h, buf, (DWORD)n, &written, NULL) || written != (DWORD)n) { ok = false; break; }
            }
            closesocket(d);
            CloseHandle(h);
            restOffset_ = 0;
            if (ok) SendLine(226, "Transfer complete");
            else SendLine(426, "Connection closed; transfer aborted");
            return true;
        }
        if (cmd == "DELE") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt) || !FileExistsW(real)) { SendLine(550, "Delete failed"); return true; }
            if (DeleteFileW(real.c_str())) SendLine(250, "Delete operation successful");
            else SendLine(550, "Delete failed");
            return true;
        }
        if (cmd == "MKD" || cmd == "XMKD") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "Create directory failed"); return true; }
            if (CreateDirectoryW(real.c_str(), NULL)) {
                SendLine(257, "\"" + EscapeFtpQuotes(WideToUtf8(virt)) + "\" created");
            } else {
                SendLine(550, "Create directory failed");
            }
            return true;
        }
        if (cmd == "RMD" || cmd == "XRMD") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt) || virt == L"/") { SendLine(550, "Remove directory failed"); return true; }
            if (RemoveDirectoryW(real.c_str())) SendLine(250, "Remove directory operation successful");
            else SendLine(550, "Remove directory failed");
            return true;
        }
        if (cmd == "RNFR") {
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt) || !ExistsAttrs(GetAttrs(real))) { SendLine(550, "RNFR failed"); return true; }
            renameFromReal_ = real;
            renameFromVirt_ = virt;
            SendLine(350, "Ready for RNTO");
            return true;
        }
        if (cmd == "RNTO") {
            if (renameFromReal_.empty()) { SendLine(503, "RNFR required first"); return true; }
            std::wstring real, virt;
            if (!ResolvePath(arg, real, virt)) { SendLine(550, "Rename failed"); renameFromReal_.clear(); return true; }
            bool ok = MoveFileExW(renameFromReal_.c_str(), real.c_str(), 0) != 0;
            renameFromReal_.clear();
            renameFromVirt_.clear();
            if (ok) SendLine(250, "Rename successful");
            else SendLine(550, "Rename failed");
            return true;
        }
        if (cmd == "STAT") {
            SendLine(211, "ADB-FTP PE Anytime PC-FTP ready");
            return true;
        }
        SendLine(502, "Command not implemented");
        return true;
    }
};

} // namespace

FtpServer::FtpServer(const Config& cfg, const std::wstring& sharedRoot, const std::wstring& dataDir)
    : cfg_(cfg), authUser_(cfg.ftpUser), authPassword_(cfg.ftpPassword),
      sharedRoot_(sharedRoot), dataDir_(dataDir), port_(cfg.ftpPort) {}

FtpServer::~FtpServer() {
    Stop();
}

void FtpServer::EnsureDriveLinks() {
    EnsureDirTreeW(sharedRoot_);
    std::set<wchar_t> mappedLetters;
    std::string mounts;
    if (ReadFileAllW(JoinPathW(dataDir_, L"mounts.ini"), mounts)) {
        for (auto line : SplitLinesA(mounts)) {
            line = TrimA(line);
            if (line.empty() || line[0] == '#') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::wstring letterW = ToUpperW(TrimW(Utf8ToWide(line.substr(eq + 1))));
            if (!letterW.empty() && letterW[0] >= L'A' && letterW[0] <= L'Z') mappedLetters.insert(letterW[0]);
        }
    }
    for (wchar_t c = L'A'; c <= L'Z'; ++c) {
        std::wstring drive = std::wstring(1, c) + L":\\";
        if (GetDriveTypeW(drive.c_str()) != DRIVE_FIXED) continue;
        if (mappedLetters.count(c)) continue;
        wchar_t vol[261] = {0};
        if (GetVolumeInformationW(drive.c_str(), vol, 261, NULL, NULL, NULL, NULL, 0)) {
            std::wstring label = vol;
            if (ContainsI(label, L"ADB-FTP")) continue;
        }
        std::wstring link = JoinPathW(sharedRoot_, std::wstring(1, c) + L"\u76d8");
        if (GetFileAttributesW(link.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
        std::wstring cmd = L"cmd.exe /c mklink /J " + QuoteArgW(link) + L" " + QuoteArgW(drive);
        CaptureResult r = RunCaptureW(cmd, 5000);
        if (!r.started || r.exitCode != 0) {
            LogW(L"failed to create drive link for " + drive);
        } else {
            LogW(L"drive link created: " + drive + L" -> " + link);
        }
    }

    // 设备目录由 FtpSession 以虚拟目录方式提供，这里不再创建 junction；
    // 同时清理旧版本创建的“设备_*”链接，避免出现重复入口。

    // 清理已经卸载的设备链接（只动本项目创建的“设备_”项）
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPathW(sharedRoot_, L"设备_*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            std::wstring stale = JoinPathW(sharedRoot_, fd.cFileName);
            if (RemoveDirectoryW(stale.c_str())) {
                LogW(L"stale device link removed: " + stale);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

bool FtpServer::Authenticate(const std::string& user, const std::string& pass) const {
    std::lock_guard<std::mutex> lk(authMutex_);
    bool userMatches = IEqualsA(user, authUser_);
    bool anon = IEqualsA(user, "anonymous") || IEqualsA(user, "ftp");
    if (authPassword_.empty()) return userMatches || anon;
    return userMatches && pass == authPassword_;
}

void FtpServer::ReloadCredentials(const std::string& user, const std::string& pass) {
    std::lock_guard<std::mutex> lk(authMutex_);
    authUser_ = user;
    authPassword_ = pass;
}

void FtpServer::WriteInfoFile() {
    EnsureDirTreeW(dataDir_);
    std::wstring ip = GetLocalIPv4String();
    std::string user, pass;
    {
        std::lock_guard<std::mutex> lk(authMutex_);
        user = authUser_;
        pass = authPassword_;
    }
    std::string content;
    content += "IP=" + WideToUtf8(ip) + "\n";
    content += "FTP_PORT=" + std::to_string(port_) + "\n";
    content += "FTP_USER=" + user + "\n";
    content += "PASSWORD_MODE=" + std::string(pass.empty() ? "none" : "custom") + "\n";
    content += "STARTED=" + WideToUtf8(NowLocalStampW()) + "\n";
    WriteFileAllW(JoinPathW(dataDir_, L"ftp_info.txt"), content);
}

bool FtpServer::Start() {
    if (running_.load()) return true;
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        LogErrorW(L"FTP socket() failed");
        return false;
    }
    NoInherit(ls);
    BOOL ex = TRUE;
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&ex, sizeof(ex));
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((u_short)port_);
    if (bind(ls, (sockaddr*)&addr, sizeof(addr)) != 0) {
        int e = WSAGetLastError();
        LogW(L"FTP bind failed on port " + std::to_wstring(port_) + L" (WSA " + std::to_wstring(e) + L")");
        closesocket(ls);
        return false;
    }
    if (listen(ls, SOMAXCONN) != 0) {
        LogErrorW(L"FTP listen failed");
        closesocket(ls);
        return false;
    }
    u_long nonblock = 1;
    ioctlsocket(ls, FIONBIO, &nonblock);
    listenSock_ = ls;
    running_.store(true);
    acceptThread_ = std::thread(&FtpServer::AcceptLoop, this);
    WriteInfoFile();
    std::string logUser, logPass;
    {
        std::lock_guard<std::mutex> lk(authMutex_);
        logUser = authUser_;
        logPass = authPassword_;
    }
    LogW(L"FTP listening on port " + std::to_wstring(port_) + L" root=" + sharedRoot_ +
         L" user=" + Utf8ToWide(logUser) + L" pwd=" + (logPass.empty() ? L"none" : L"custom"));
    return true;
}

void FtpServer::Stop() {
    bool wasRunning = running_.exchange(false);
    SOCKET ls = listenSock_;
    listenSock_ = INVALID_SOCKET;
    if (ls != INVALID_SOCKET) {
        int cr = closesocket(ls);
        if (cr != 0) {
            LogW(L"FTP stop close listener failed wsa=" + std::to_wstring(WSAGetLastError()));
        }
    }
    {
        std::lock_guard<std::mutex> lk(clientsMutex_);
        for (SOCKET c : clients_) {
            shutdown(c, SD_BOTH);
        }
    }
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
    for (int i = 0; i < 100 && activeClients_.load() > 0; ++i) {
        Sleep(20);
    }
    if (wasRunning) LogW(L"FTP stopped");
}

void FtpServer::AcceptLoop() {
    while (running_.load()) {
        SOCKET ls = listenSock_;
        if (ls == INVALID_SOCKET) break;
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(ls, &rfds);
        timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        int sel = select(0, &rfds, NULL, NULL, &tv);
        if (!running_.load()) break;
        if (sel <= 0) continue;
        if (!FD_ISSET(ls, &rfds)) continue;
        SOCKET c = accept(ls, NULL, NULL);
        if (c == INVALID_SOCKET) {
            if (!running_.load()) break;
            Sleep(20);
            continue;
        }
        NoInherit(c);
        activeClients_.fetch_add(1);
        {
            std::lock_guard<std::mutex> lk(clientsMutex_);
            clients_.insert(c);
        }
        std::thread(&FtpServer::HandleClient, this, c).detach();
    }
}

void FtpServer::HandleClient(SOCKET s) {
    u_long blocking = 0;
    ioctlsocket(s, FIONBIO, &blocking);
    DWORD rcvTo = 600000;
    DWORD sndTo = 30000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rcvTo, sizeof(rcvTo));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&sndTo, sizeof(sndTo));
    int nodelay = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    FtpSession session(s, this, sharedRoot_, dataDir_, HiddenLinkNamesForPeer(dataDir_, PeerIpText(s)));
    session.Run();
    RemoveClient(s);
    closesocket(s);
    ClientFinished();
}

void FtpServer::RemoveClient(SOCKET s) {
    std::lock_guard<std::mutex> lk(clientsMutex_);
    clients_.erase(s);
}

void FtpServer::ClientFinished() {
    activeClients_.fetch_sub(1);
}