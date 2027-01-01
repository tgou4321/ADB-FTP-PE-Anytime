#include "common.h"
#include "heartbeat.h"

#include <wincrypt.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <sstream>

namespace {

HANDLE g_hbKickEvent = NULL;

// 和电脑端控制台的档案同步互斥，避免两边同时覆盖同一个临时档案
struct NamedProfileLock {
    HANDLE h = nullptr;
    NamedProfileLock() {
        h = CreateMutexW(nullptr, FALSE, L"Local\\AdbFtpPeAnytime_ProfileSync");
        if (h) {
            DWORD w = WaitForSingleObject(h, 30000);
            if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) {
                CloseHandle(h);
                h = nullptr;
            }
        }
    }
    ~NamedProfileLock() {
        if (h) {
            ReleaseMutex(h);
            CloseHandle(h);
        }
    }
};

std::map<std::string, std::string> ParseIniText(const std::string& rawIn) {
    std::map<std::string, std::string> m;
    std::string raw = rawIn;
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    for (auto line : SplitLinesA(raw)) {
        line = TrimA(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = ToUpperA(TrimA(line.substr(0, eq)));
        std::string val = TrimA(line.substr(eq + 1));
        if (!key.empty()) m[key] = val;
    }
    return m;
}

std::map<std::string, std::string> LoadIniFile(const std::wstring& path) {
    std::string raw;
    if (!ReadFileAllW(path, raw)) return {};
    return ParseIniText(raw);
}

bool RemoteProfileMatches(const std::string& raw,
                          const std::string& pcId, const std::string& pcName,
                          const std::string& pcIp, const std::string& ftpPort,
                          const std::string& ftpUser, const std::string& ftpPass,
                          const std::string& adbPort) {
    auto m = ParseIniText(raw);
    auto val = [&](const char* key) -> std::string {
        auto it = m.find(key);
        return it == m.end() ? std::string() : it->second;
    };
    return m.count("PC_ID") && m.count("PC_NAME") && m.count("PC_IP") &&
           m.count("FTP_PORT") && m.count("FTP_USER") && m.count("FTP_PASSWORD") &&
           m.count("ADB_PORT") &&
           val("PC_ID") == pcId && val("PC_NAME") == pcName &&
           val("PC_IP") == pcIp && val("FTP_PORT") == ftpPort &&
           val("FTP_USER") == ftpUser && val("FTP_PASSWORD") == ftpPass &&
           val("ADB_PORT") == adbPort;
}

std::string IniSafe(std::string v) {
    for (char& c : v) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    return TrimA(v);
}

std::wstring ReadMachineGuid() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0,
                      KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) {
        return L"";
    }
    wchar_t buf[512] = {0};
    DWORD cb = sizeof(buf) - sizeof(wchar_t);
    DWORD type = 0;
    LONG r = RegQueryValueExW(key, L"MachineGuid", nullptr, &type,
                              reinterpret_cast<LPBYTE>(buf), &cb);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return L"";
    if (cb >= sizeof(buf)) return L"";
    buf[cb / sizeof(wchar_t)] = 0;
    return TrimW(buf);
}

std::string Sha256HexLower(const std::string& data) {
    HCRYPTPROV prov = 0;
    if (!CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return std::string();
    }
    HCRYPTHASH hash = 0;
    if (!CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash)) {
        CryptReleaseContext(prov, 0);
        return std::string();
    }
    std::string hex;
    if (data.size() <= 0xFFFFFFFFu &&
        CryptHashData(hash, reinterpret_cast<const BYTE*>(data.data()),
                      static_cast<DWORD>(data.size()), 0)) {
        BYTE digest[32] = {0};
        DWORD len = sizeof(digest);
        if (CryptGetHashParam(hash, HP_HASHVAL, digest, &len, 0)) {
            static const char* digits = "0123456789abcdef";
            for (DWORD i = 0; i < len; ++i) {
                hex.push_back(digits[(digest[i] >> 4) & 0xF]);
                hex.push_back(digits[digest[i] & 0xF]);
            }
        }
    }
    CryptDestroyHash(hash);
    CryptReleaseContext(prov, 0);
    return hex;
}

bool ValidPcId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id) {
        if (!std::isalnum(c) && c != '.' && c != '_' && c != '-') return false;
    }
    return true;
}

std::wstring GetHostNameW() {
    wchar_t buf[256] = {0};
    DWORD n = 255;
    if (!GetComputerNameW(buf, &n)) return L"pc";
    std::wstring s = TrimW(buf);
    return s.empty() ? L"pc" : s;
}

struct PcIdentity {
    std::string id;
    std::string name;
};

bool EnsurePcIdentity(const std::wstring& rootDir, PcIdentity& out) {
    std::wstring dataDir = JoinPathW(rootDir, L"data");
    EnsureDirTreeW(dataDir);
    std::wstring idPath = JoinPathW(dataDir, L"pc_id.ini");
    auto map = LoadIniFile(idPath);
    std::string savedId = map.count("PC_ID") ? map["PC_ID"] : "";
    std::wstring savedName = map.count("PC_NAME") ? Utf8ToWide(map["PC_NAME"]) : L"";
    std::wstring savedMachine = map.count("MACHINE_GUID") ? Utf8ToWide(map["MACHINE_GUID"]) : L"";
    std::wstring host = GetHostNameW();
    std::wstring machine = ReadMachineGuid();

    bool valid = ValidPcId(savedId);
    bool machineChanged = !machine.empty() && !savedMachine.empty() &&
                          !IEqualsW(machine, savedMachine);
    if (valid && !machineChanged) {
        out.id = savedId;
        out.name = savedName.empty() ? IniSafe(WideToUtf8(host)) : IniSafe(WideToUtf8(savedName));
        if (out.name.empty()) out.name = WideToUtf8(host);
        return true;
    }

    std::string slug;
    for (unsigned char c : WideToUtf8(host)) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == '-') slug.push_back(static_cast<char>(c));
        else slug.push_back('-');
    }
    size_t b = slug.find_first_not_of('-');
    size_t e = slug.find_last_not_of('-');
    slug = (b == std::string::npos) ? std::string() : slug.substr(b, e - b + 1);
    if (slug.empty()) slug = "pc";
    if (slug.size() > 32) slug.resize(32);
    std::string suffix = "local";
    if (!machine.empty()) {
        std::string hex = Sha256HexLower(WideToUtf8(machine));
        if (hex.size() >= 8) suffix = hex.substr(0, 8);
    }
    out.id = slug + "-" + suffix;
    out.name = IniSafe(WideToUtf8(host));
    if (out.name.empty()) out.name = "pc";

    std::string text;
    text += "PC_ID=" + out.id + "\n";
    text += "PC_NAME=" + out.name + "\n";
    text += "MACHINE_GUID=" + WideToUtf8(machine) + "\n";
    text += "CREATED=" + WideToUtf8(NowLocalStampW()) + "\n";
    WriteFileAllW(idPath, text);
    return ValidPcId(out.id);
}

bool IsUsableLocalIp(const std::string& ip) {
    if (ip.empty()) return false;
    if (ip.rfind("127.", 0) == 0 || ip.rfind("169.254.", 0) == 0) return false;
    in_addr a{};
    return inet_pton(AF_INET, ip.c_str(), &a) == 1;
}

std::set<std::string> ListLocalIPv4() {
    std::set<std::string> result;
    ULONG size = 0;
    DWORD flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, nullptr, &size);
    if (rc != ERROR_BUFFER_OVERFLOW || size == 0) return result;
    std::vector<unsigned char> buf(size);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &size);
    if (rc != NO_ERROR) return result;
    for (auto* a = addrs; a; a = a->Next) {
        if (a->OperStatus == IfOperStatusDown) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            char ip[64] = {0};
            if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) result.insert(ip);
        }
    }
    return result;
}

std::string ResolveHeartbeatIp(const std::map<std::string, std::string>& ftpInfo) {
    std::string ip;
    auto it = ftpInfo.find("IP");
    if (it != ftpInfo.end()) ip = TrimA(it->second);
    if (!IsUsableLocalIp(ip)) ip.clear();
    if (!ip.empty()) {
        auto local = ListLocalIPv4();
        if (!local.empty() && local.find(ip) == local.end()) ip.clear();
    }
    if (ip.empty()) {
        std::string fallback = WideToUtf8(GetLocalIPv4String());
        if (IsUsableLocalIp(fallback)) ip = fallback;
    }
    return IsUsableLocalIp(ip) ? ip : std::string();
}

std::wstring BuildAdbCommand(const std::wstring& rootDir) {
    std::wstring adb = JoinPathW(rootDir, L"tools\\platform-tools\\adb.exe");
    if (FileExistsW(adb)) return QuoteArgW(adb);
    return L"adb";
}

CaptureResult RunAdb(const std::wstring& cmd, DWORD timeoutMs) {
    return RunCaptureW(cmd, timeoutMs);
}

std::wstring QuoteShellDouble(const std::wstring& s) {
    // 用于传给 adb shell 的整段参数；保留内部单引号，不处理内部双引号。
    return L"\"" + s + L"\"";
}

void CleanupTemp(const std::wstring& a, const std::wstring& b) {
    if (!a.empty()) DeleteFileW(a.c_str());
    if (!b.empty()) DeleteFileW(b.c_str());
}

} // namespace

namespace Heartbeat {

bool RunOnce(const std::wstring& rootDir) {
    NamedProfileLock profileSyncLock;
    PcIdentity pc;
    if (!EnsurePcIdentity(rootDir, pc)) {
        LogW(L"heartbeat skipped: cannot resolve pc identity");
        return false;
    }
    std::wstring idW = Utf8ToWide(pc.id);
    auto ftpInfo = LoadIniFile(JoinPathW(rootDir, L"data\\ftp_info.txt"));
    std::string pcIp = ResolveHeartbeatIp(ftpInfo);
    if (pcIp.empty()) {
        LogW(L"heartbeat skipped: no valid local IPv4");
        return false;
    }
    auto cfg = LoadIniFile(JoinPathW(rootDir, L"config.ini"));
    std::string ftpPort = ftpInfo.count("FTP_PORT") ? TrimA(ftpInfo["FTP_PORT"]) : "";
    if (ftpPort.empty() && cfg.count("FTP_PORT")) ftpPort = TrimA(cfg["FTP_PORT"]);
    if (ftpPort.empty()) ftpPort = "2121";
    std::string ftpUser = ftpInfo.count("FTP_USER") ? TrimA(ftpInfo["FTP_USER"]) : "";
    if (ftpUser.empty() && cfg.count("FTP_USER")) ftpUser = TrimA(cfg["FTP_USER"]);
    if (ftpUser.empty()) ftpUser = "anytime";
    std::string ftpPass = cfg.count("FTP_PASSWORD") ? TrimA(cfg["FTP_PASSWORD"]) : "";
    std::string adbPort = cfg.count("PORT") ? TrimA(cfg["PORT"]) : "";
    if (adbPort.empty()) adbPort = "5555";
    std::string pcName = IniSafe(pc.name);
    std::string ipSafe = IniSafe(pcIp);

    wchar_t tmpDirRaw[MAX_PATH] = {0};
    DWORD tn = GetTempPathW(MAX_PATH, tmpDirRaw);
    std::wstring tmpDir = (tn > 0 && tn < MAX_PATH) ? std::wstring(tmpDirRaw) : std::wstring(L".\\");
    if (!tmpDir.empty() && tmpDir.back() != L'\\' && tmpDir.back() != L'/') tmpDir += L"\\";
    std::wstring pcInfoTmp = tmpDir + L"adbfp_pc_" + idW + L".ini";
    std::wstring seenTmp = tmpDir + L"adbfp_seen_" + idW + L".seen";

    // 1) 电脑档案：仅缺失时由手机端选择；已有档案不覆盖密码/端口
    std::string infoText;
    infoText += "PC_ID=" + pc.id + "\n";
    infoText += "PC_NAME=" + pcName + "\n";
    infoText += "PC_IP=" + ipSafe + "\n";
    infoText += "FTP_PORT=" + IniSafe(ftpPort) + "\n";
    infoText += "FTP_USER=" + IniSafe(ftpUser) + "\n";
    infoText += "FTP_PASSWORD=" + IniSafe(ftpPass) + "\n";
    infoText += "ADB_PORT=" + IniSafe(adbPort) + "\n";
    infoText += "UPDATED=" + WideToUtf8(NowLocalStampW()) + "\n";
    bool havePcInfo = WriteFileAllW(pcInfoTmp, infoText);

    // 2) 心跳 .seen：每轮都更新当前电脑
    long long epoch = static_cast<long long>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    std::string seenText;
    seenText += "PC_ID=" + pc.id + "\n";
    seenText += "PC_IP=" + ipSafe + "\n";
    seenText += "LAST_SEEN_EPOCH=" + std::to_string(epoch) + "\n";
    seenText += "LAST_SEEN=" + WideToUtf8(NowLocalStampW()) + "\n";
    if (!WriteFileAllW(seenTmp, seenText)) {
        CleanupTemp(pcInfoTmp, seenTmp);
        LogW(L"heartbeat skipped: cannot write temp seen file");
        return false;
    }

    std::wstring adb = BuildAdbCommand(rootDir);
    CaptureResult devRes = RunAdb(adb + L" devices", 8000);
    if (!devRes.started || devRes.timedOut) {
        CleanupTemp(pcInfoTmp, seenTmp);
        LogW(L"heartbeat skipped: adb devices unavailable");
        return false;
    }

    std::vector<std::wstring> serials;
    for (const auto& line : SplitLinesA(devRes.output)) {
        std::string t = TrimA(line);
        if (t.empty()) continue;
        std::istringstream iss(t);
        std::string serial, state;
        if (!(iss >> serial >> state)) continue;
        if (state != "device") continue;
        if (!serial.empty()) serials.push_back(Utf8ToWide(serial));
    }

    std::set<std::wstring> seenKeys;
    int probed = 0, updatedSeen = 0, newProfiles = 0, refreshedProfiles = 0;
    const std::wstring remoteDir = L"/data/adb/adbfp_pe_anytime/pcs";
    const std::wstring remoteSeen = L"/data/local/tmp/adbfp_seen_" + idW + L".seen";
    const std::wstring remoteInfo = L"/data/local/tmp/adbfp_pc_" + idW + L".ini";
    const std::wstring remoteSeenFinal = remoteDir + L"/" + idW + L".seen";
    const std::wstring remoteInfoFinal = remoteDir + L"/" + idW + L".ini";

    for (const auto& serial : serials) {
        if (g_shutdownRequested.load()) break;
        CaptureResult propRes = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" shell getprop ro.serialno", 6000);
        std::wstring hwKey = TrimW(Utf8ToWide(propRes.output));
        if (hwKey.find(L'\n') != std::wstring::npos) {
            // 多行输出时取第一行
            hwKey = TrimW(hwKey.substr(0, hwKey.find(L'\n')));
        }
        if (hwKey.empty() || IEqualsW(hwKey, L"unknown") || IEqualsW(hwKey, L"null") ||
            !propRes.started || propRes.timedOut) {
            hwKey = serial;
        }
        if (!seenKeys.insert(hwKey).second) continue;
        ++probed;

        CaptureResult pushSeen = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" push " + QuoteArgW(seenTmp) + L" " + remoteSeen,
            10000);
        if (!pushSeen.started || pushSeen.timedOut || pushSeen.exitCode != 0) continue;

        std::wstring suSeen;
        suSeen += L"su -c 'umask 077; mkdir -p " + remoteDir + L"; ";
        suSeen += L"chown root:root /data/adb/adbfp_pe_anytime " + remoteDir + L"; ";
        suSeen += L"chmod 700 /data/adb/adbfp_pe_anytime " + remoteDir + L"; ";
        suSeen += L"cp " + remoteSeen + L" " + remoteSeenFinal + L".tmp; ";
        suSeen += L"chmod 600 " + remoteSeenFinal + L".tmp; ";
        suSeen += L"mv -f " + remoteSeenFinal + L".tmp " + remoteSeenFinal + L"; ";
        suSeen += L"rm -f " + remoteSeen + L"'";
        CaptureResult wrSeen = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" shell " + QuoteShellDouble(suSeen), 10000);
        if (wrSeen.started && !wrSeen.timedOut && wrSeen.exitCode == 0) ++updatedSeen;

        if (!havePcInfo) continue;
        // 手机里已有本机档案：先读出来比对本机当前配置；
        // 只有缺失，或当前电脑档案内容有变化时才推送（只更新本机 pc_id 对应的档案）。
        CaptureResult testRes = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" shell " +
                QuoteShellDouble(L"su -c 'test -s " + remoteInfoFinal + L" && echo OK'"),
            6000);
        bool existed = false;
        if (testRes.started && !testRes.timedOut && testRes.output.find("OK") != std::string::npos) {
            existed = true;
            CaptureResult catRes = RunAdb(
                adb + L" -s " + QuoteArgW(serial) + L" shell " +
                    QuoteShellDouble(L"su -c 'cat " + remoteInfoFinal + L"'"),
                6000);
            if (!catRes.started || catRes.timedOut || catRes.exitCode != 0) {
                continue;  // 读不到旧档案时保持原样，不乱覆盖
            }
            if (RemoteProfileMatches(catRes.output, pc.id, pcName, ipSafe,
                                     IniSafe(ftpPort), IniSafe(ftpUser),
                                     IniSafe(ftpPass), IniSafe(adbPort))) {
                continue;
            }
            LogW(L"heartbeat profile changed, refreshing " + idW + L" on device");
        }
        CaptureResult pushInfo = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" push " + QuoteArgW(pcInfoTmp) + L" " + remoteInfo,
            10000);
        if (!pushInfo.started || pushInfo.timedOut || pushInfo.exitCode != 0) continue;

        std::wstring suInfo;
        suInfo += L"su -c 'umask 077; mkdir -p " + remoteDir + L"; ";
        suInfo += L"chown root:root /data/adb/adbfp_pe_anytime " + remoteDir + L"; ";
        suInfo += L"chmod 700 /data/adb/adbfp_pe_anytime " + remoteDir + L"; ";
        suInfo += L"cp " + remoteInfo + L" " + remoteInfoFinal + L".tmp; ";
        suInfo += L"chmod 600 " + remoteInfoFinal + L".tmp; ";
        suInfo += L"mv -f " + remoteInfoFinal + L".tmp " + remoteInfoFinal + L"; ";
        suInfo += L"if [ ! -f /data/adb/adbfp_pe_anytime/selected_pc ]; then echo " + idW +
                 L" > /data/adb/adbfp_pe_anytime/selected_pc; chmod 600 /data/adb/adbfp_pe_anytime/selected_pc; fi; ";
        suInfo += L"cp " + remoteInfoFinal + L" /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; ";
        suInfo += L"chmod 600 /data/adb/modules/adbfp_pe_anytime/pc_info.ini 2>/dev/null; ";
        suInfo += L"rm -f " + remoteInfo + L"'";
        CaptureResult wrInfo = RunAdb(
            adb + L" -s " + QuoteArgW(serial) + L" shell " + QuoteShellDouble(suInfo), 12000);
        if (wrInfo.started && !wrInfo.timedOut && wrInfo.exitCode == 0) {
            if (existed) ++refreshedProfiles; else ++newProfiles;
        }
    }

    CleanupTemp(pcInfoTmp, seenTmp);
    std::wstring logLine = L"heartbeat done pc=" + idW + L" online=" +
                           std::to_wstring(serials.size()) + L" pushed=" +
                           std::to_wstring(updatedSeen) + L" new_profiles=" +
                           std::to_wstring(newProfiles) + L" refreshed_profiles=" +
                           std::to_wstring(refreshedProfiles);
    LogW(logLine);
    return true;
}

void Kick() {
    HANDLE ev = g_hbKickEvent;
    if (ev) SetEvent(ev);
}

void StartLoop(std::wstring rootDir) {
    HANDLE kickEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_hbKickEvent = kickEvent;
    // 首次等待约 5 秒，避免和守护进程启动/挂载抢资源；启动期间配置有变化则提前跑
    for (int i = 0; i < 10 && !g_shutdownRequested.load(); ++i) {
        if (kickEvent) {
            if (WaitForSingleObject(kickEvent, 500) == WAIT_OBJECT_0) {
                ResetEvent(kickEvent);
                LogW(L"heartbeat kicked during startup");
                break;
            }
        } else {
            Sleep(500);
        }
    }
    while (!g_shutdownRequested.load()) {
        ULONGLONG start = GetTickCount64();
        RunOnce(rootDir);
        const ULONGLONG interval = 300000ULL;
        while (!g_shutdownRequested.load()) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= interval) break;
            ULONGLONG remain = interval - elapsed;
            DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(500, remain));
            DWORD w = kickEvent ? WaitForSingleObject(kickEvent, waitMs)
                                : (Sleep(waitMs), WAIT_TIMEOUT);
            if (w == WAIT_OBJECT_0) {
                ResetEvent(kickEvent);
                LogW(L"heartbeat kicked: config/device changed, running immediately");
                break;
            }
        }
    }
    if (kickEvent) {
        g_hbKickEvent = NULL;
        CloseHandle(kickEvent);
    }
}

} // namespace Heartbeat
