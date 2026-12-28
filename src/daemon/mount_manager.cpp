#include "mount_manager.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cwctype>
#include <sstream>
#include <set>
#include <thread>

namespace {

std::wstring NormalizeLetter(const std::wstring& raw) {
    std::wstring s = ToUpperW(TrimW(raw));
    if (s.empty()) return L"";
    if (s.size() >= 2 && s[1] == L':') s = s.substr(0, 1);
    if (s.size() == 2 && s[0] == L'P' && s[1] == L':') return L"P:";
    if (s.size() == 1 && s[0] >= L'A' && s[0] <= L'Z') return std::wstring(1, s[0]) + L":";
    if (s.size() == 2 && s[0] >= L'A' && s[0] <= L'Z' && s[1] == L':') return s;
    return L"";
}

bool IsPlaceholderA(std::string s) {
    s = ToLowerA(TrimA(s));
    return s.empty() || s == "null" || s == "unknown" || s == "android" || s == "unknown model";
}

std::wstring CollapseSpacesW(const std::wstring& in) {
    std::wstring out;
    bool lastSpace = false;
    for (wchar_t c : in) {
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') {
            if (!out.empty() && !lastSpace) { out.push_back(L' '); lastSpace = true; }
        } else {
            out.push_back(c);
            lastSpace = false;
        }
    }
    return TrimW(out);
}

bool HasUtf8Bom(const std::string& data) {
    return data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF;
}

std::vector<std::string> ExtractIpPorts(const std::string& text) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        if (!isdigit((unsigned char)text[i])) { ++i; continue; }
        size_t j = i;
        int dots = 0;
        while (j < text.size() && (isdigit((unsigned char)text[j]) || text[j] == '.')) {
            if (text[j] == '.') ++dots;
            ++j;
        }
        if (dots == 3 && j < text.size() && text[j] == ':') {
            std::string ip = text.substr(i, j - i);
            size_t k = j + 1;
            while (k < text.size() && isdigit((unsigned char)text[k])) ++k;
            std::string port = text.substr(j + 1, k - (j + 1));
            std::string ep = ip + ":" + port;
            int pnum = 0;
            std::string host;
            if (ValidIpv4A(ip) && ParseHostPortA(ep, host, pnum)) {
                if (std::find(out.begin(), out.end(), ep) == out.end()) out.push_back(ep);
                i = k;
                continue;
            }
        }
        i = j > i ? j : i + 1;
    }
    return out;
}

} // namespace

MountManager::MountManager(const Config& cfg, const std::wstring& rootDir)
    : cfg_(cfg), rootDir_(rootDir) {
    dataDir_ = JoinPathW(rootDir_, L"data");
    logsDir_ = JoinPathW(rootDir_, L"logs");
    EnsureDirTreeW(dataDir_);
    EnsureDirTreeW(logsDir_);
    adbPath_ = FindProjectAdbPath();
    driveDir_ = JoinPathW(rootDir_, L"tools\\AndroidFiles\\drive");
    runtimeRoot_ = JoinPathW(dataDir_, L"drive_runtime");
    dotnetRoot_ = JoinPathW(rootDir_, L"tools\\dotnet9");
    LoadMappings();
    LoadEndpoints();
    DeleteFileW(JoinPathW(dataDir_, L"rename_state.txt").c_str());
}

MountManager::~MountManager() {
    Shutdown();
}

void MountManager::LoadMappings() {
    mappings_.clear();
    mappingsDirty_ = false;
    std::string raw;
    if (!ReadFileAllW(JoinPathW(dataDir_, L"mounts.ini"), raw)) return;
    for (auto line : SplitLinesA(raw)) {
        line = TrimA(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::wstring key = ToLowerW(TrimW(Utf8ToWide(line.substr(0, eq))));
        std::wstring letter = NormalizeLetter(Utf8ToWide(line.substr(eq + 1)));
        if (!key.empty() && !letter.empty()) mappings_[key] = letter;
    }
}

void MountManager::SaveMappings() {
    std::string out = "# ADB-FTP PE Anytime device drive mapping by TuGou\r\n# key=drive\r\n";
    for (const auto& kv : mappings_) {
        out += WideToUtf8(kv.first) + "=" + WideToUtf8(kv.second) + "\r\n";
    }
    WriteFileAllW(JoinPathW(dataDir_, L"mounts.ini"), out);
    mappingsDirty_ = false;
}

void MountManager::LoadDriveNames() {
    driveNames_.clear();
    std::string raw;
    if (!ReadFileAllW(JoinPathW(dataDir_, L"drive_names.ini"), raw)) return;
    for (auto line : SplitLinesA(raw)) {
        line = TrimA(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::wstring key = ToLowerW(TrimW(Utf8ToWide(line.substr(0, eq))));
        std::wstring name = TrimW(Utf8ToWide(line.substr(eq + 1)));
        if (!key.empty() && !name.empty()) driveNames_[key] = name;
    }
}

void MountManager::LoadEndpoints() {
    endpoints_.clear();
    std::string raw;
    if (ReadFileAllW(JoinPathW(dataDir_, L"endpoints.txt"), raw)) {
        for (auto line : SplitLinesA(raw)) {
            line = TrimA(line);
            std::string host;
            int port = 0;
            if (ParseHostPortA(line, host, port)) {
                if (std::find(endpoints_.begin(), endpoints_.end(), line) == endpoints_.end()) endpoints_.push_back(line);
            }
        }
    }
    std::wstring pref = TrimW(cfg_.deviceSerial);
    if (!pref.empty()) {
        std::string ep = WideToUtf8(pref);
        std::string host;
        int port = 0;
        if (ParseHostPortA(ep, host, port)) {
            if (std::find(endpoints_.begin(), endpoints_.end(), ep) == endpoints_.end()) endpoints_.push_back(ep);
        }
    }
}

void MountManager::SaveEndpoints() {
    std::string out;
    for (const auto& ep : endpoints_) out += ep + "\r\n";
    WriteFileAllW(JoinPathW(dataDir_, L"endpoints.txt"), out);
}

void MountManager::AddEndpoint(const std::string& ep, bool& changed) {
    std::string host;
    int port = 0;
    if (!ParseHostPortA(ep, host, port)) return;
    if (std::find(endpoints_.begin(), endpoints_.end(), ep) == endpoints_.end()) {
        endpoints_.push_back(ep);
        changed = true;
    }
}

std::vector<MountManager::RawDevice> MountManager::GetAdbDevices() {
    std::vector<RawDevice> out;
    if (!FileExistsW(adbPath_)) return out;
    CaptureResult r = RunCaptureW(QuoteArgW(adbPath_) + L" devices -l", 6000);
    if (!r.started) return out;
    for (auto line : SplitLinesA(r.output)) {
        line = TrimA(line);
        if (line.empty()) continue;
        if (line.rfind("List of devices", 0) == 0) continue;
        if (line.find("* daemon") != std::string::npos) continue;
        std::istringstream iss(line);
        std::string serial, state;
        if (!(iss >> serial >> state)) continue;
        if (serial.empty() || serial[0] == '*') continue;
        RawDevice d;
        d.serial = serial;
        d.state = ToLowerA(state);
        d.network = (serial.find(':') != std::string::npos);
        d.model = "Android";
        std::string tok;
        while (iss >> tok) {
            if (tok.rfind("model:", 0) == 0) d.model = tok.substr(6);
        }
        if (d.model.empty()) d.model = "Android";
        out.push_back(d);
    }
    return out;
}

std::wstring MountManager::FormatDeviceLabel(const std::wstring& name) {
    std::wstring s = CollapseSpacesW(name);
    if (s.empty()) return L"Android";
    static const wchar_t* prefixes[] = {L"redmi ", L"xiaomi ", L"poco ", L"pocophone "};
    std::wstring low = ToLowerW(s);
    for (auto p : prefixes) {
        std::wstring ps(p);
        if (low.rfind(ps, 0) == 0) {
            std::wstring rest = TrimW(s.substr(ps.size()));
            if (rest.size() >= 3) { s = rest; break; }
        }
    }
    if (s.size() > 9) {
        s = s.substr(0, 9);
        while (!s.empty() && s.back() == L' ') s.pop_back();
        if (!s.empty() && s.back() >= 0xD800 && s.back() <= 0xDBFF) s.pop_back();
    }
    if (s.empty()) s = L"Android";
    return s;
}

MountManager::InfoCache MountManager::QueryDeviceInfo(const RawDevice& dev, bool force) {
    std::wstring adbKey = ToLowerW(Utf8ToWide(dev.serial));
    ULONGLONG now = GetTickCount64();
    auto it = infoCache_.find(adbKey);
    if (it != infoCache_.end() && it->second.resolved && !force) return it->second;
    if (it != infoCache_.end() && !force && !it->second.hwSerial.empty() && now - it->second.lastTry < 30000) return it->second;

    std::wstring script = L"settings get global device_name; getprop ro.serialno; getprop ro.boot.serialno; getprop ro.product.marketname; getprop ro.product.vendor.marketname; getprop ro.product.odm.marketname; getprop ro.product.model";
    std::wstring cmd = QuoteArgW(adbPath_) + L" -s " + QuoteArgW(Utf8ToWide(dev.serial)) + L" shell \"" + script + L"\"";
    CaptureResult r = RunCaptureW(cmd, 8000);
    InfoCache ic;
    ic.lastTry = now;
    bool got = false;
    if (r.started && !r.timedOut) {
        std::vector<std::string> lines = SplitLinesA(r.output);
        auto getLine = [&](size_t idx) -> std::string {
            if (idx >= lines.size()) return std::string();
            return TrimA(lines[idx]);
        };
        std::string devName = getLine(0);
        std::string s1 = getLine(1);
        std::string s2 = getLine(2);
        std::string market = getLine(3);
        std::string vendor = getLine(4);
        std::string odm = getLine(5);
        std::string model = getLine(6);
        // Android 10/LineageOS 上 settings 服务未就绪时可能返回
        // "cmd: Can't find service: settings"，不能把它当设备名/序列号。
        auto badShellLine = [](const std::string& v) -> bool {
            std::string low = ToLowerA(v);
            if (low.rfind("cmd:", 0) == 0) return true;
            if (low.rfind("error:", 0) == 0) return true;
            if (low.find("can't find service") != std::string::npos) return true;
            if (low.find("not found") != std::string::npos) return true;
            return false;
        };
        auto goodLine = [&](const std::string& v) -> bool {
            return !IsPlaceholderA(v) && !badShellLine(v);
        };
        if (!goodLine(s1)) s1.clear();
        if (!goodLine(s2)) s2.clear();
        std::string hw = !IsPlaceholderA(s1) ? s1 : (!IsPlaceholderA(s2) ? s2 : dev.serial);
        std::string cands[5] = {devName, market, vendor, odm, model};
        std::string friendly;
        for (int i = 0; i < 5; ++i) {
            if (goodLine(cands[i])) { friendly = cands[i]; break; }
        }
        if (IsPlaceholderA(friendly) && !IsPlaceholderA(dev.model)) friendly = dev.model;
        if (IsPlaceholderA(friendly)) friendly = dev.serial;
        if (!hw.empty() && !friendly.empty()) {
            got = true;
            ic.hwSerial = Utf8ToWide(hw);
            ic.label = FormatDeviceLabel(Utf8ToWide(friendly));
            ic.resolved = true;
        }
    }
    if (!got) {
        if (it != infoCache_.end() && !it->second.hwSerial.empty()) ic.hwSerial = it->second.hwSerial;
        else ic.hwSerial = Utf8ToWide(dev.serial);
        std::wstring fallback = Utf8ToWide(dev.model);
        std::replace(fallback.begin(), fallback.end(), L'_', L' ');
        ic.label = FormatDeviceLabel(fallback);
        ic.resolved = false;
    }
    infoCache_[adbKey] = ic;
    return ic;
}

std::vector<MountManager::Group> MountManager::BuildGroups(const std::vector<RawDevice>& online) {
    std::vector<Group> groups;
    std::map<std::wstring, size_t> index;
    for (const auto& dev : online) {
        InfoCache ic = QueryDeviceInfo(dev, false);
        std::wstring key = ToLowerW(ic.hwSerial);
        if (key.empty()) key = ToLowerW(Utf8ToWide(dev.serial));
        auto it = index.find(key);
        if (it == index.end()) {
            Group g;
            g.key = key;
            g.hwDisplay = ic.hwSerial.empty() ? Utf8ToWide(dev.serial) : ic.hwSerial;
            g.label = ic.label;
            auto nit = driveNames_.find(key);
            if (nit != driveNames_.end() && !nit->second.empty()) g.label = nit->second;
            g.model = Utf8ToWide(dev.model);
            g.chosen = dev;
            g.usb = !dev.network;
            g.endpoints.push_back(dev);
            index[key] = groups.size();
            groups.push_back(g);
        } else {
            Group& g = groups[it->second];
            g.endpoints.push_back(dev);
            if (!dev.network && !g.usb) {
                g.usb = true;
                g.chosen = dev;
                g.label = ic.label;
                g.hwDisplay = ic.hwSerial.empty() ? Utf8ToWide(dev.serial) : ic.hwSerial;
                g.model = Utf8ToWide(dev.model);
            }
            auto nit = driveNames_.find(key);
            if (nit != driveNames_.end() && !nit->second.empty()) g.label = nit->second;
        }
    }
    return groups;
}

bool MountManager::IsLetterUsed(const std::wstring& letter) {
    if (letter.size() < 1) return true;
    for (const auto& kv : mappings_) {
        if (IEqualsW(kv.second, letter)) return true;
    }
    DWORD mask = GetLogicalDrives();
    wchar_t c = (wchar_t)towupper(letter[0]);
    if (c >= L'A' && c <= L'Z') {
        if (mask & (1u << (c - L'A'))) return true;
    }
    if (DirExistsW(letter + L"\\")) return true;
    return false;
}

std::wstring MountManager::AllocateLetter(const std::wstring& exclude) {
    std::vector<wchar_t> candidates;
    wchar_t pref = (cfg_.mount.size() > 0) ? cfg_.mount[0] : L'P';
    if (pref >= L'A' && pref <= L'Z') candidates.push_back(pref);
    for (wchar_t c = L'P'; c <= L'Z'; ++c) {
        if (c != pref) candidates.push_back(c);
    }
    for (wchar_t c : candidates) {
        std::wstring letter = std::wstring(1, c) + L":";
        if (!IEqualsW(letter, exclude) && !IsLetterUsed(letter)) return letter;
    }
    return L"";
}

bool MountManager::EnsureMappings(std::vector<Group>& groups) {
    bool dirty = false;
    for (auto& g : groups) {
        if (mappings_.count(g.key)) continue;
        bool migrated = false;
        for (const auto& ep : g.endpoints) {
            std::wstring ak = ToLowerW(Utf8ToWide(ep.serial));
            if (ak != g.key && mappings_.count(ak)) {
                mappings_[g.key] = mappings_[ak];
                mappings_.erase(ak);
                migrated = true;
                dirty = true;
                break;
            }
        }
        if (!migrated) {
            std::wstring letter = AllocateLetter(L"");
            if (!letter.empty()) {
                mappings_[g.key] = letter;
                dirty = true;
            }
        }
    }
    if (dirty) mappingsDirty_ = true;
    return dirty;
}

bool MountManager::IsManaged(const Group& g) {
    if (cfg_.manageAll) return true;
    std::set<std::wstring> allow;
    for (auto token : SplitW(cfg_.manageList, L';')) {
        token = ToLowerW(TrimW(token));
        if (!token.empty()) allow.insert(token);
    }
    std::wstring single = ToLowerW(TrimW(cfg_.deviceSerial));
    if (!single.empty()) allow.insert(single);
    if (allow.empty()) return true;
    if (allow.count(g.key)) return true;
    for (const auto& ep : g.endpoints) {
        if (allow.count(ToLowerW(Utf8ToWide(ep.serial)))) return true;
    }
    return false;
}

bool MountManager::PatchDllLabel(const std::wstring& dllPath, const std::wstring& label) {
    std::string bytes;
    if (!ReadFileAllW(dllPath, bytes)) return false;
    std::wstring pattern = L"ADB-FTP P";
    const char* pat = (const char*)pattern.data();
    size_t patLen = pattern.size() * sizeof(wchar_t);
    if (bytes.size() < patLen) return false;
    size_t pos = std::string::npos;
    for (size_t i = 0; i + patLen <= bytes.size(); ++i) {
        if (memcmp(bytes.data() + i, pat, patLen) == 0) { pos = i; break; }
    }
    if (pos == std::string::npos) {
        LogW(L"label pattern not found in " + dllPath);
        return true;
    }
    wchar_t slot[9];
    memset(slot, 0, sizeof(slot));
    size_t n = std::min<size_t>(label.size(), 9);
    for (size_t i = 0; i < n; ++i) slot[i] = label[i];
    if (n > 0 && slot[n - 1] >= 0xD800 && slot[n - 1] <= 0xDBFF) slot[n - 1] = 0;
    memcpy(&bytes[pos], slot, sizeof(slot));
    return WriteFileAllW(dllPath, bytes);
}

bool MountManager::EnsureRuntime(const std::wstring& runtimeDir, const std::wstring& label) {
    if (!EnsureDirTreeW(runtimeDir)) return false;
    const wchar_t* files[] = {L"AdbDrive.exe", L"AdbDrive.deps.json", L"AdbDrive.runtimeconfig.json", L"AdbDrive.dll", L"winfsp-msil.dll"};
    for (auto f : files) {
        std::wstring src = JoinPathW(driveDir_, f);
        std::wstring dst = JoinPathW(runtimeDir, f);
        if (!FileExistsW(src)) {
            LogW(L"missing driver file: " + src);
            return false;
        }
        if (!CopyFileOverwriteW(src, dst)) {
            LogW(L"copy driver file failed: " + dst);
            return false;
        }
    }
    std::wstring dll = JoinPathW(runtimeDir, L"AdbDrive.dll");
    if (!PatchDllLabel(dll, label)) {
        LogW(L"patch AdbDrive.dll failed: " + dll);
        return false;
    }
    return true;
}

bool MountManager::ChildDriveBusy(ChildProc& c, ULONGLONG now) {
    if (!c.process) return false;
    IO_COUNTERS io{};
    if (GetProcessIoCounters(c.process, &io)) {
        ULONGLONG dr = io.ReadTransferCount > c.lastIoRead ? io.ReadTransferCount - c.lastIoRead : 0;
        ULONGLONG dw = io.WriteTransferCount > c.lastIoWrite ? io.WriteTransferCount - c.lastIoWrite : 0;
        c.lastIoRead = io.ReadTransferCount;
        c.lastIoWrite = io.WriteTransferCount;
        // 空闲时 AdbDrive 只有几十到几百字节心跳；512 KB/轮以上视为真有文件读写
        if (dr + dw >= 512ULL * 1024ULL) c.lastActiveMs = now;
    }
    return c.lastActiveMs != 0 && now - c.lastActiveMs < 6000ULL;
}

void MountManager::WriteRenameState(const std::wstring& phase, const std::wstring& drive,
                                    const std::wstring& name) {
    if (phase == L"done") renameDoneAt_ = GetTickCount64();
    if (phase != L"done") renameDoneAt_ = 0;
    renamePhase_ = phase;
    std::string text = WideToUtf8(phase) + "|" + WideToUtf8(drive) + "|" + WideToUtf8(name) + "\r\n";
    WriteFileAllW(JoinPathW(dataDir_, L"rename_state.txt"), text);
}

bool MountManager::StartChild(const Group& g, const std::wstring& mount, ChildProc& out) {
    std::wstring labelTag;
    for (wchar_t c : g.label) labelTag += std::to_wstring((unsigned)c) + L"_";
    std::wstring runtimeDir = JoinPathW(runtimeRoot_, BashSafeKey(g.key) + L"_" + labelTag);
    if (!EnsureRuntime(runtimeDir, g.label)) return false;
    std::wstring runExe = JoinPathW(runtimeDir, L"AdbDrive.exe");
    if (!FileExistsW(runExe)) return false;

    SetEnvironmentVariableW(L"DOTNET_ROOT", dotnetRoot_.c_str());
    SetEnvironmentVariableW(L"DOTNET_ROLL_FORWARD", L"LatestMajor");

    wchar_t letter = mount.empty() ? L'P' : mount[0];
    std::wstring outLog = JoinPathW(logsDir_, std::wstring(L"adbdrive_") + letter + L".out.log");
    std::wstring errLog = JoinPathW(logsDir_, std::wstring(L"adbdrive_") + letter + L".err.log");
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hOut = CreateFileW(outLog.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hErr = CreateFileW(errLog.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hNul == INVALID_HANDLE_VALUE) hNul = NULL;

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | (hNul ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hNul;
    si.hStdOutput = (hOut != INVALID_HANDLE_VALUE) ? hOut : hNul;
    si.hStdError = (hErr != INVALID_HANDLE_VALUE) ? hErr : ((hOut != INVALID_HANDLE_VALUE) ? hOut : hNul);
    if (!si.hStdOutput || !si.hStdError) si.dwFlags &= ~STARTF_USESTDHANDLES;

    std::wstring cmd = QuoteArgW(runExe) + L" --adb " + QuoteArgW(adbPath_) +
                       L" --serial " + QuoteArgW(Utf8ToWide(g.chosen.serial)) +
                       L" --mount " + QuoteArgW(mount) +
                       L" --root " + QuoteArgW(cfg_.root) + L" --writable";
    std::vector<wchar_t> cmdbuf(cmd.begin(), cmd.end());
    cmdbuf.push_back(0);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    BOOL ok = CreateProcessW(NULL, cmdbuf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, runtimeDir.c_str(), &si, &pi);
    if (hOut != INVALID_HANDLE_VALUE) CloseHandle(hOut);
    if (hErr != INVALID_HANDLE_VALUE) CloseHandle(hErr);
    if (hNul) CloseHandle(hNul);
    if (!ok) {
        LogW(L"CreateProcess AdbDrive failed WSA/err=" + std::to_wstring(GetLastError()));
        return false;
    }
    CloseHandle(pi.hThread);
    out = ChildProc();
    out.process = pi.hProcess;
    out.key = g.key;
    out.mount = mount;
    out.serialAdb = g.chosen.serial;
    out.label = g.label;
    out.startMs = GetTickCount64();
    out.lastActiveMs = out.startMs;
    IO_COUNTERS startIo{};
    if (GetProcessIoCounters(pi.hProcess, &startIo)) {
        out.lastIoRead = startIo.ReadTransferCount;
        out.lastIoWrite = startIo.WriteTransferCount;
    }
    out.mounted = false;
    LogW(L"drive-label: " + g.label + L" [" + g.hwDisplay + L"]");
    return true;
}

void MountManager::TerminateChild(ChildProc& c, bool notify) {
    if (c.process) {
        TerminateProcess(c.process, 0);
        WaitForSingleObject(c.process, 1500);
        CloseHandle(c.process);
        c.process = NULL;
    }
    if (notify) {
        std::wstring root = c.mount + L"\\";
        for (int i = 0; i < 30; ++i) {
            if (!DirExistsW(root)) break;
            Sleep(50);
        }
        NotifyDriveChange(root, false);
    }
    LogW(L"unmount:" + c.mount + L" [" + Utf8ToWide(c.serialAdb) + L"]");
}

void MountManager::SaveChildrenFile() {
    std::string out = "# ADB-FTP PE Anytime child processes by TuGou\r\n# key|pid|mount|serial\r\n";
    for (const auto& kv : children_) {
        const ChildProc& c = kv.second;
        if (!c.process) continue;
        DWORD pid = GetProcessId(c.process);
        out += WideToUtf8(c.key) + "|" + std::to_string(pid) + "|" + WideToUtf8(c.mount) + "|" + c.serialAdb + "\r\n";
    }
    WriteFileAllW(JoinPathW(dataDir_, L"children.ini"), out);
}

void MountManager::ClearChildrenFile() {
    std::string out = "# ADB-FTP PE Anytime child processes by TuGou\r\n# key|pid|mount|serial\r\n";
    WriteFileAllW(JoinPathW(dataDir_, L"children.ini"), out);
}

void MountManager::CleanupOldChildren() {
    std::string raw;
    if (!ReadFileAllW(JoinPathW(dataDir_, L"children.ini"), raw)) return;
    for (auto line : SplitLinesA(raw)) {
        line = TrimA(line);
        if (line.empty() || line[0] == '#') continue;
        auto parts = SplitW(Utf8ToWide(line), L'|');
        if (parts.size() < 4) continue;
        DWORD pid = (DWORD)_wtoi(parts[1].c_str());
        if (pid == 0) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (!h) continue;
        wchar_t img[MAX_PATH * 2];
        DWORD sz = MAX_PATH * 2;
        bool ours = false;
        if (QueryFullProcessImageNameW(h, 0, img, &sz)) {
            std::wstring path = img;
            if (ContainsI(path, rootDir_) && ContainsI(path, L"AdbDrive.exe")) ours = true;
        }
        if (ours) {
            TerminateProcess(h, 0);
            WaitForSingleObject(h, 1500);
            LogW(L"cleanup stale child pid=" + std::to_wstring(pid));
        }
        CloseHandle(h);
    }
    ClearChildrenFile();
}

bool MountManager::TryConnectEndpoint(const std::string& ep) {
    std::string host;
    int port = 0;
    if (!ParseHostPortA(ep, host, port)) return false;
    if (!TcpOpenA(host, port, 300)) return false;
    CaptureResult r = RunCaptureW(QuoteArgW(adbPath_) + L" connect " + QuoteArgW(Utf8ToWide(ep)), 5000);
    LogW(L"adb connect " + Utf8ToWide(ep) + L" -> " + Utf8ToWide(TrimA(r.output)));
    return r.started;
}

bool MountManager::TrySavedEndpoints(const std::set<std::string>& onlineSerials) {
    bool connected = false;
    for (const auto& ep : endpoints_) {
        if (onlineSerials.count(ep)) continue;
        if (TryConnectEndpoint(ep)) connected = true;
    }
    if (connected) Sleep(300);
    return connected;
}

bool MountManager::TryMdns(const std::set<std::string>& onlineSerials) {
    CaptureResult r = RunCaptureW(QuoteArgW(adbPath_) + L" mdns services", 5000);
    if (!r.started || r.timedOut) return false;
    auto found = ExtractIpPorts(r.output);
    bool connected = false;
    bool changed = false;
    for (const auto& ep : found) {
        AddEndpoint(ep, changed);
        if (onlineSerials.count(ep)) continue;
        if (TryConnectEndpoint(ep)) connected = true;
    }
    if (changed) SaveEndpoints();
    if (connected) Sleep(300);
    return connected;
}

bool MountManager::TryLanScan(const std::set<std::string>& onlineSerials) {
    auto hosts = ScanLanHosts(cfg_.port, 550);
    bool connected = false;
    bool changed = false;
    for (const auto& ip : hosts) {
        std::string ep = ip + ":" + std::to_string(cfg_.port);
        AddEndpoint(ep, changed);
        if (onlineSerials.count(ep)) continue;
        if (TryConnectEndpoint(ep)) connected = true;
    }
    if (changed) SaveEndpoints();
    if (connected) Sleep(300);
    return connected;
}

void MountManager::WriteStatus(const std::vector<std::string>& lines) {
    std::vector<std::string> unique;
    std::set<std::string> seen;
    for (const auto& l : lines) {
        if (seen.insert(l).second) unique.push_back(l);
    }
    std::string content;
    for (size_t i = 0; i < unique.size(); ++i) {
        if (i > 0) content += "\r\n";
        content += unique[i];
    }
    if (content != lastStatus_) {
        lastStatus_ = content;
        WriteFileAllW(JoinPathW(dataDir_, L"mounts_status.txt"), content);
    }
}

void MountManager::Step() {
    EnsureDirTreeW(dataDir_);
    if (renameDoneAt_ != 0 && GetTickCount64() - renameDoneAt_ > 4000ULL) {
        renameDoneAt_ = 0;
        renamePhase_.clear();
        DeleteFileW(JoinPathW(dataDir_, L"rename_state.txt").c_str());
    }
    LoadDriveNames();
    if (!FileExistsW(adbPath_)) {
        LogW(L"adb.exe not found: " + adbPath_);
        WriteStatus({"|-|-|waiting-for-device"});
        lastOnlineCount_ = 0;
        return;
    }

    auto devices = GetAdbDevices();
    std::vector<RawDevice> online;
    std::set<std::string> onlineSerials;
    for (const auto& d : devices) {
        if (d.state == "device") {
            online.push_back(d);
            onlineSerials.insert(d.serial);
        }
    }

    bool epChanged = false;
    for (const auto& d : online) {
        if (d.network) AddEndpoint(d.serial, epChanged);
    }
    if (epChanged) SaveEndpoints();

    ULONGLONG now = GetTickCount64();
    bool connectedAny = false;
    if (now - lastEndpointTry_ >= 30000) {
        lastEndpointTry_ = now;
        if (TrySavedEndpoints(onlineSerials)) connectedAny = true;
    }
    if (now - lastMdns_ >= 120000) {
        lastMdns_ = now;
        if (TryMdns(onlineSerials)) connectedAny = true;
    }
    if (cfg_.allowLanScan && now - lastLanScan_ >= (ULONGLONG)cfg_.lanScanInterval * 1000ULL) {
        lastLanScan_ = now;
        if (TryLanScan(onlineSerials)) connectedAny = true;
    }
    if (connectedAny) {
        devices = GetAdbDevices();
        online.clear();
        onlineSerials.clear();
        for (const auto& d : devices) {
            if (d.state == "device") {
                online.push_back(d);
                onlineSerials.insert(d.serial);
            }
        }
    }
    lastOnlineCount_ = (int)online.size();

    auto groups = BuildGroups(online);
    EnsureMappings(groups);
    if (mappingsDirty_) SaveMappings();

    std::map<std::wstring, Desired> desired;
    for (const auto& g : groups) {
        if (!IsManaged(g)) continue;
        auto mit = mappings_.find(g.key);
        if (mit == mappings_.end()) continue;
        Desired d;
        d.key = g.key;
        d.hwDisplay = g.hwDisplay;
        d.label = g.label;
        d.model = g.model;
        d.serialAdb = g.chosen.serial;
        d.mount = mit->second;
        desired[g.key] = d;
    }

    for (auto& kv : children_) ChildDriveBusy(kv.second, now);

    // Stop children that are no longer desired or whose endpoint/mount changed.
    for (auto it = children_.begin(); it != children_.end();) {
        auto dit = desired.find(it->first);
        bool baseKeep = dit != desired.end() &&
                    IEqualsW(dit->second.mount, it->second.mount) &&
                    IEqualsA(dit->second.serialAdb, it->second.serialAdb);
        bool labelChanged = baseKeep && !IEqualsW(dit->second.label, it->second.label);
        bool ioBusy = it->second.lastActiveMs != 0 && now - it->second.lastActiveMs < 6000ULL;
        bool keep = baseKeep && !labelChanged;
        if (baseKeep && labelChanged && (g_activeTransfers.load() > 0 || ioBusy)) {
            // 新名字要重挂驱动才会生效；传输/盘内读写中先不动，等空闲再重挂
            keep = true;
            WriteRenameState(L"pending", it->second.mount, dit->second.label);
            if (renameDeferLogged_.insert(it->first).second) {
                LogW(L"rename deferred until transfer done: " + it->second.mount);
            }
        } else if (!labelChanged) {
            renameDeferLogged_.erase(it->first);
        }
        if (!keep) {
            if (labelChanged && baseKeep) {
                ULONGLONG now2 = GetTickCount64();
                ChildDriveBusy(it->second, now2);
                bool busyNow = g_activeTransfers.load() > 0 ||
                               (it->second.lastActiveMs != 0 && now2 - it->second.lastActiveMs < 6000ULL);
                if (busyNow) {
                    WriteRenameState(L"pending", it->second.mount, dit->second.label);
                    if (renameDeferLogged_.insert(it->first).second) {
                        LogW(L"rename deferred until transfer done: " + it->second.mount);
                    }
                    ++it;
                    continue;
                }
            }
            if (labelChanged) WriteRenameState(L"applying", it->second.mount, dit->second.label);
            TerminateChild(it->second, true);
            renameDeferLogged_.erase(it->first);
            it = children_.erase(it);
            SaveChildrenFile();
        } else {
            ++it;
        }
    }

    std::vector<std::string> status;
    for (const auto& d : devices) {
        if (d.state != "device") status.push_back(d.serial + "|-|" + d.model + "|" + d.state);
    }

    for (const auto& g : groups) {
        auto dit = desired.find(g.key);
        if (dit == desired.end()) {
            status.push_back(WideToUtf8(g.hwDisplay) + "|-|" + WideToUtf8(g.model) + "|not-managed");
            continue;
        }
        Desired& ds = dit->second;
        std::wstring mount = ds.mount;
        std::wstring driveRoot = mount + L"\\";
        auto cit = children_.find(g.key);
        if (cit != children_.end()) {
            ChildProc& c = cit->second;
            ChildDriveBusy(c, now);
            DWORD w = c.process ? WaitForSingleObject(c.process, 0) : WAIT_OBJECT_0;
            if (w == WAIT_OBJECT_0) {
                LogW(L"drive-exited:" + mount + L" [" + Utf8ToWide(c.serialAdb) + L"]");
                if (c.process) CloseHandle(c.process);
                c.process = NULL;
                children_.erase(cit);
                SaveChildrenFile();
            } else {
                if (DirExistsW(driveRoot)) {
                    if (!c.mounted) {
                        c.mounted = true;
                        NotifyDriveChange(driveRoot, true);
                        LogW(L"mounted:" + mount + L" [" + Utf8ToWide(c.serialAdb) + L" " + c.label + L"]");
                        if (renamePhase_ == L"applying" && IEqualsW(c.label, ds.label)) {
                            WriteRenameState(L"done", mount, c.label);
                        }
                    }
                    conflictCounts_.erase(g.key);
                    status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(mount) + "|" + WideToUtf8(g.model) + "|mounted");
                    continue;
                } else {
                    ULONGLONG age = (GetTickCount64() - c.startMs) / 1000;
                    if (age > 25) {
                        LogW(L"mount-timeout:" + mount + L" [" + Utf8ToWide(c.serialAdb) + L"]");
                        bool isNet = c.serialAdb.find(':') != std::string::npos;
                        std::string ser = c.serialAdb;
                        TerminateChild(c, false);
                        children_.erase(cit);
                        SaveChildrenFile();
                        if (isNet) RunCaptureW(QuoteArgW(adbPath_) + L" disconnect " + QuoteArgW(Utf8ToWide(ser)), 3000);
                        status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(mount) + "|" + WideToUtf8(g.model) + "|mounting-retry");
                    } else {
                        status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(mount) + "|" + WideToUtf8(g.model) + "|mounting");
                    }
                    continue;
                }
            }
        }

        // No child for this device.
        if (DirExistsW(driveRoot)) {
            int cnt = ++conflictCounts_[g.key];
            if (cnt >= 3) {
                std::wstring newLetter = AllocateLetter(mount);
                if (!newLetter.empty()) {
                    mappings_[g.key] = newLetter;
                    SaveMappings();
                    LogW(L"reassign:" + g.key + L" -> " + newLetter);
                    ds.mount = newLetter;
                    conflictCounts_[g.key] = 0;
                }
            }
            status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(ds.mount) + "|" + WideToUtf8(g.model) + "|drive-busy");
            continue;
        }

        conflictCounts_.erase(g.key);
        ChildProc child;
        if (StartChild(g, mount, child)) {
            children_[g.key] = child;
            SaveChildrenFile();
            LogW(L"mounting:" + mount + L" [" + Utf8ToWide(child.serialAdb) + L" " + g.label + L"]");
            status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(mount) + "|" + WideToUtf8(g.model) + "|mounting");
        } else {
            LogW(L"mount-failed:" + mount + L" [" + g.hwDisplay + L"]");
            status.push_back(WideToUtf8(g.hwDisplay) + "|" + WideToUtf8(mount) + "|" + WideToUtf8(g.model) + "|mount-error");
        }
    }

    if (online.empty()) status.push_back("|-|-|waiting-for-device");
    WriteStatus(status);
}

void MountManager::RunLoop() {
    lastStatus_.clear();
    WriteStatus({"|-|-|starting"});
    ULONGLONG nextTick = 0;
    while (!g_shutdownRequested.load()) {
        ULONGLONG now = GetTickCount64();
        if (now >= nextTick) {
            try {
                Step();
            } catch (...) {
                LogW(L"mount-manager exception");
            }
            nextTick = GetTickCount64() + (lastOnlineCount_ > 0 ? 3000ULL : 5000ULL);
        }
        ULONGLONG now2 = GetTickCount64();
        DWORD waitMs = nextTick > now2 ? (DWORD)std::min<ULONGLONG>(nextTick - now2, 1000ULL) : 1;
        DWORD w = WaitForSingleObject(g_wakeEvent, waitMs);
        if (w == WAIT_OBJECT_0) ResetEvent(g_wakeEvent);
    }
    Shutdown();
}

void MountManager::Shutdown() {
    renamePhase_.clear();
    renameDoneAt_ = 0;
    DeleteFileW(JoinPathW(dataDir_, L"rename_state.txt").c_str());
    for (auto& kv : children_) {
        TerminateChild(kv.second, true);
    }
    children_.clear();
    ClearChildrenFile();
    // 守护进程退出后不要再把旧的 mounted 记录留给前端
    WriteStatus({"|-|-|stopped"});
    LogW(L"mount manager stopped");
}