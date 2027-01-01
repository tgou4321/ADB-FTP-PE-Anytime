#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tcpmib.h>
#include <tlhelp32.h>
#include <taskschd.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "diagnostics.h"
#include "generated_version.h"

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace AdbfpDiag {
namespace {

// MinGW 的 taskschd.h 只声明了这些 GUID；工具链没有自带对应的 uuid 导入库，直接写值最稳。
const GUID kCLSIDTaskScheduler = {0x0f87369f, 0xa4e5, 0x4cfc, {0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd}};
const GUID kIIDITaskService = {0x2faba4c7, 0x4da9, 0x4013, {0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85}};
const GUID kIIDIExecAction = {0x4c3d624d, 0xfd6b, 0x49a3, {0xb9, 0xb7, 0x09, 0xcb, 0x3c, 0xd3, 0xf0, 0x47}};

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string Upper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

std::string Lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string ReadFileBytes(const std::wstring& path, size_t maxBytes = 8 * 1024 * 1024) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || (uint64_t)size.QuadPart > maxBytes) {
        CloseHandle(h);
        return std::string();
    }
    std::string data((size_t)size.QuadPart, 0);
    DWORD read = 0;
    if (!ReadFile(h, &data[0], (DWORD)data.size(), &read, nullptr)) {
        CloseHandle(h);
        return std::string();
    }
    CloseHandle(h);
    data.resize(read);
    return data;
}

bool FileExistsW(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string NormalizePathForCompare(std::wstring p) {
    for (wchar_t& c : p) if (c == L'/') c = L'\\';
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return Lower(WideToUtf8(p));
}

bool PathEndsWith(const std::wstring& path, const std::wstring& suffix) {
    std::string p = NormalizePathForCompare(path);
    std::string s = NormalizePathForCompare(suffix);
    return p.size() >= s.size() && p.compare(p.size() - s.size(), s.size(), s) == 0;
}

std::map<std::string, std::string> LoadIni(const std::wstring& path) {
    std::map<std::string, std::string> m;
    std::string raw = ReadFileBytes(path);
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    std::istringstream in(raw);
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Upper(Trim(line.substr(0, eq)));
        if (!key.empty()) m[key] = Trim(line.substr(eq + 1));
    }
    return m;
}

std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
    }
    return out;
}

std::wstring SystemDir() {
    wchar_t buf[MAX_PATH] = {0};
    UINT n = GetSystemDirectoryW(buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"C:\\Windows\\System32";
    return std::wstring(buf, n);
}

// 隐藏运行命令行并收集输出（用于只读的 netsh 查询，不弹控制台窗口）
std::string RunHidden(const std::wstring& cmdline, DWORD timeoutMs, int* exitCode) {
    if (exitCode) *exitCode = -1;
    HANDLE outR = nullptr, outW = nullptr;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&outR, &outW, &sa, 0)) return std::string();
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hNul;
    si.hStdOutput = outW;
    si.hStdError = outW;

    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                             nullptr, nullptr, &si, &pi);
    CloseHandle(outW);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
    if (!ok) {
        CloseHandle(outR);
        return std::string();
    }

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
        DWORD w = WaitForSingleObject(pi.hProcess, 30);
        if (w == WAIT_OBJECT_0) {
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
            break;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = killed ? -1 : (int)code;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(outR);
    return out;
}

bool ReadWinFspInstallDir(std::wstring& installDir) {
    struct KeySpec { HKEY root; const wchar_t* sub; REGSAM view; };
    KeySpec specs[] = {
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\WinFsp", KEY_WOW64_32KEY},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WinFsp", KEY_WOW64_64KEY},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\WinFsp", 0},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WinFsp", 0},
    };
    for (const auto& sp : specs) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(sp.root, sp.sub, 0, KEY_READ | sp.view, &key) != ERROR_SUCCESS) continue;
        wchar_t buf[1024] = {0};
        DWORD cb = sizeof(buf) - sizeof(wchar_t);
        DWORD type = 0;
        LONG r = RegQueryValueExW(key, L"InstallDir", nullptr, &type,
                                  reinterpret_cast<LPBYTE>(buf), &cb);
        RegCloseKey(key);
        if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        if (cb >= sizeof(buf)) continue;
        buf[cb / sizeof(wchar_t)] = 0;
        std::wstring dir = buf;
        if (!dir.empty()) {
            if (dir.back() != L'\\' && dir.back() != L'/') dir.push_back(L'\\');
            installDir = dir;
            return true;
        }
    }
    return false;
}

bool QueryServiceRunning(const wchar_t* name, bool& exists) {
    exists = false;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return false;
    }
    exists = true;
    SERVICE_STATUS st{};
    bool running = QueryServiceStatus(svc, &st) != FALSE && st.dwCurrentState == SERVICE_RUNNING;
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return running;
}

DWORD FindProcessPidLocal(const std::wstring& exeName) {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(exeName.c_str(), pe.szExeFile) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

std::wstring ProcessBaseName(DWORD pid) {
    if (pid == 0) return L"";
    if (pid == 4) return L"System";
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return L"";
    wchar_t buf[1024] = {0};
    DWORD n = 1024;
    std::wstring name;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
        std::wstring full(buf, n);
        size_t pos = full.find_last_of(L"\\/");
        name = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
    }
    CloseHandle(p);
    return name;
}

DWORD FindListeningPid(int port) {
    if (port < 1 || port > 65535) return 0;
    DWORD size = 0;
    DWORD rc = GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET,
                                   TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (rc != ERROR_INSUFFICIENT_BUFFER || size == 0) return 0;
    std::vector<unsigned char> buf(size);
    rc = GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET,
                             TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (rc != NO_ERROR) return 0;
    auto* table = reinterpret_cast<PMIB_TCPTABLE_OWNER_PID>(buf.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const auto& row = table->table[i];
        int p = (int)ntohs((u_short)row.dwLocalPort);
        if (p == port && row.dwState == MIB_TCP_STATE_LISTEN) return row.dwOwningPid;
    }
    return 0;
}

void AddCheck(Report& r, const std::string& name, int level, const std::string& detail) {
    r.checks.push_back({name, level, detail});
    if (level == 0) ++r.ok;
    else if (level == 1) ++r.warn;
    else ++r.fail;
}

void BuildReportText(Report& r) {
    std::ostringstream o;
    o << "环境自检完成：" << r.ok << " 项正常";
    if (r.warn) o << "，" << r.warn << " 项提醒";
    if (r.fail) o << "，" << r.fail << " 项异常";
    o << "\n";
    for (const auto& c : r.checks) {
        const char* tag = c.level == 0 ? "[正常]" : (c.level == 1 ? "[提醒]" : "[异常]");
        o << tag << " " << c.name << "：" << c.detail << "\n";
    }
    r.text = o.str();
}

void CheckTaskScheduler(Report& r) {
    bool comInit = false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hrInit)) comInit = true;
    else if (hrInit == RPC_E_CHANGED_MODE) comInit = false;

    ITaskService* svc = nullptr;
    HRESULT hr = CoCreateInstance(kCLSIDTaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                  kIIDITaskService, reinterpret_cast<void**>(&svc));
    if (FAILED(hr) || !svc) {
        AddCheck(r, "计划任务", 2,
                 "无法连接 Windows 任务计划服务，开机不会自动启动守护；请确认 Task Scheduler 服务正常后重试");
        if (comInit) CoUninitialize();
        return;
    }
    VARIANT empty;
    VariantInit(&empty);
    hr = svc->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        svc->Release();
        AddCheck(r, "计划任务", 2, "连接任务计划服务失败，无法确认守护任务是否存在；请运行 4-重启服务.bat");
        if (comInit) CoUninitialize();
        return;
    }
    ITaskFolder* root = nullptr;
    BSTR rootPath = SysAllocString(L"\\");
    hr = svc->GetFolder(rootPath, &root);
    SysFreeString(rootPath);
    if (FAILED(hr) || !root) {
        svc->Release();
        AddCheck(r, "计划任务", 2, "读取任务计划根目录失败；请运行 4-重启服务.bat 重新注册");
        if (comInit) CoUninitialize();
        return;
    }

    const wchar_t* daemonTaskName = L"ADB-FTP PE Anytime - Daemon";
    IRegisteredTask* task = nullptr;
    BSTR taskName = SysAllocString(daemonTaskName);
    hr = root->GetTask(taskName, &task);
    SysFreeString(taskName);
    if (FAILED(hr) || !task) {
        root->Release();
        svc->Release();
        AddCheck(r, "计划任务", 2,
                 "未找到计划任务 ADB-FTP PE Anytime - Daemon，开机不会自动启动守护；请运行 4-重启服务.bat");
        if (comInit) CoUninitialize();
        return;
    }

    TASK_STATE state = TASK_STATE_UNKNOWN;
    task->get_State(&state);
    bool pathOk = true;
    ITaskDefinition* def = nullptr;
    if (SUCCEEDED(task->get_Definition(&def)) && def) {
        IActionCollection* actions = nullptr;
        if (SUCCEEDED(def->get_Actions(&actions)) && actions) {
            LONG count = 0;
            actions->get_Count(&count);
            pathOk = false;
            for (LONG i = 1; i <= count; ++i) {
                IAction* act = nullptr;
                if (FAILED(actions->get_Item(i, &act)) || !act) continue;
                IExecAction* exec = nullptr;
                if (SUCCEEDED(act->QueryInterface(kIIDIExecAction, reinterpret_cast<void**>(&exec))) && exec) {
                    BSTR path = nullptr;
                    if (SUCCEEDED(exec->get_Path(&path)) && path) {
                        if (PathEndsWith(path, L"\\bin\\anytime_daemon.exe")) pathOk = true;
                        SysFreeString(path);
                    }
                    exec->Release();
                }
                act->Release();
            }
            actions->Release();
        }
        def->Release();
    }
    task->Release();

    // 旧版独立心跳任务如果还在，提示清理（心跳已并入 daemon）
    bool oldHeartbeat = false;
    BSTR hbName = SysAllocString(L"ADB-FTP PE Anytime - Heartbeat");
    IRegisteredTask* hbTask = nullptr;
    if (SUCCEEDED(root->GetTask(hbName, &hbTask)) && hbTask) {
        oldHeartbeat = true;
        hbTask->Release();
    }
    SysFreeString(hbName);
    root->Release();
    svc->Release();

    std::string detail;
    int level = 0;
    if (state == TASK_STATE_DISABLED) {
        level = 2;
        detail = "计划任务已被禁用，开机不会自动启动守护；请运行 4-重启服务.bat 重新启用";
    } else if (!pathOk) {
        level = 2;
        detail = "计划任务动作不是本项目 bin\\anytime_daemon.exe，启动会失败；请运行 4-重启服务.bat 重新注册";
    } else if (oldHeartbeat) {
        level = 2;
        detail = "守护任务正常，但仍有旧的独立心跳计划任务；心跳现已内置守护，请运行 4-重启服务.bat 清理";
    } else {
        const char* st = (state == TASK_STATE_RUNNING) ? "运行中" :
                         (state == TASK_STATE_READY) ? "就绪（随登录/每分钟检查启动）" : "已注册";
        detail = std::string("计划任务已注册，状态：") + st + "；独立心跳任务已移除";
    }
    AddCheck(r, "计划任务", level, detail);
    if (comInit) CoUninitialize();
}

struct PortSummary {
    std::string text;
    int level = 0;
};

Report BuildChecks(const std::wstring& baseDir) {
    Report r;
    std::wstring installDir;
    bool hasReg = ReadWinFspInstallDir(installDir);
    std::wstring dllPath = installDir + L"bin\\winfsp-x64.dll";
    std::wstring sysPath = installDir + L"bin\\winfsp-x64.sys";

    // 1. WinFsp 运行库与服务
    bool svcExists = false;
    bool svcRunning = QueryServiceRunning(L"WinFsp.Launcher", svcExists);
    if (!hasReg || !FileExistsW(dllPath)) {
        AddCheck(r, "WinFsp 运行库", 2,
                 "未检测到 WinFsp 或缺少 bin\\winfsp-x64.dll，手机盘无法挂载；请运行 0-一键使用.bat 按提示安装");
    } else if (!svcExists) {
        AddCheck(r, "WinFsp 运行库", 2,
                 "WinFsp 文件存在，但 WinFsp.Launcher 服务未注册；请重新运行 WinFsp 安装包修复");
    } else if (!svcRunning) {
        AddCheck(r, "WinFsp 运行库", 2,
                 "WinFsp.Launcher 服务未运行，手机盘无法挂载；请重启电脑，或重新运行 0-一键使用.bat 修复");
    } else {
        AddCheck(r, "WinFsp 运行库", 0, "已安装，WinFsp.Launcher 服务运行中");
    }

    // 2. 虚拟盘挂载组件与驱动文件
    std::wstring adbDrive = baseDir + L"\\tools\\AndroidFiles\\drive\\AdbDrive.exe";
    bool driveOk = FileExistsW(adbDrive);
    bool sysOk = hasReg && FileExistsW(sysPath);
    if (!driveOk && !sysOk) {
        AddCheck(r, "虚拟盘驱动", 2,
                 "缺少 tools\\AndroidFiles\\drive\\AdbDrive.exe 和 WinFsp 驱动文件，手机盘无法挂载；请重新解压完整运行包并运行 0-一键使用.bat");
    } else if (!driveOk) {
        AddCheck(r, "虚拟盘驱动", 2,
                 "缺少挂载组件 tools\\AndroidFiles\\drive\\AdbDrive.exe，手机盘无法挂载；请重新解压完整运行包后重试");
    } else if (!sysOk) {
        AddCheck(r, "虚拟盘驱动", 2,
                 "缺少 WinFsp 驱动文件 winfsp-x64.sys，手机盘无法挂载；请重新安装 WinFsp 或运行 0-一键使用.bat");
    } else {
        AddCheck(r, "虚拟盘驱动", 0, "AdbDrive 挂载组件和 WinFsp 驱动文件齐全");
    }

    // 3. 防火墙规则（netsh 普通权限可读，不弹窗）
    {
        std::wstring sys = SystemDir();
        std::wstring cmd = L"\"" + sys + L"\\netsh.exe\" advfirewall firewall show rule name=\"ADB-FTP PE Anytime - Daemon (Private)\"";
        int code = -1;
        std::string out = RunHidden(cmd, 6000, &code);
        bool found = out.find("ADB-FTP PE Anytime - Daemon (Private)") != std::string::npos;
        if (code == 0 && found) {
            AddCheck(r, "防火墙规则", 0, "已放行专用网络（ADB-FTP PE Anytime - Daemon (Private)）");
        } else if (code == -1) {
            AddCheck(r, "防火墙规则", 2,
                     "读取防火墙规则超时，无法确认是否放行；请手动检查 Windows 防火墙的入站规则");
        } else {
            AddCheck(r, "防火墙规则", 2,
                     "缺少专用网络放行规则，手机可能连不上电脑 FTP；请运行 4-重启服务.bat 或 scripts\\ensure_firewall.ps1");
        }
    }

    // 4. 计划任务
    CheckTaskScheduler(r);

    // 5. 端口占用与配置
    {
        auto cfg = LoadIni(baseDir + L"\\config.ini");
        int ftpPort = 2121, adbPort = 5555;
        if (cfg.count("FTP_PORT")) ftpPort = atoi(cfg["FTP_PORT"].c_str());
        if (cfg.count("PORT")) adbPort = atoi(cfg["PORT"].c_str());
        bool ownDaemon = FindProcessPidLocal(L"anytime_daemon.exe") != 0;
        if (ftpPort < 1 || ftpPort > 65535) {
            AddCheck(r, "端口占用", 2,
                     "config.ini 里的 FTP_PORT 无效；请运行 1-初始化配置.bat 重新设置 1-65535 的端口");
        } else if (adbPort < 1 || adbPort > 65535) {
            AddCheck(r, "端口占用", 2,
                     "config.ini 里的 PORT（无线 ADB 端口）无效；请运行 1-初始化配置.bat 重新设置");
        } else {
            DWORD pid = FindListeningPid(ftpPort);
            std::wstring owner = ProcessBaseName(pid);
            std::string ownerUtf8 = WideToUtf8(owner);
            if (pid != 0) {
                if (_wcsicmp(owner.c_str(), L"anytime_daemon.exe") == 0) {
                    AddCheck(r, "端口占用", 0,
                             "FTP 端口 " + std::to_string(ftpPort) + " 正由本项目守护监听；无线 ADB 端口配置 " +
                             std::to_string(adbPort) + " 有效");
                } else {
                    std::string who = ownerUtf8.empty() ? ("PID " + std::to_string((unsigned long)pid)) : ownerUtf8;
                    AddCheck(r, "端口占用", 2,
                             "FTP 端口 " + std::to_string(ftpPort) + " 被其他程序 " + who +
                             " 占用，守护无法监听 FTP；请关闭占用程序或修改 FTP_PORT");
                }
            } else if (ownDaemon) {
                AddCheck(r, "端口占用", 2,
                         "守护进程正在运行，但 FTP 端口 " + std::to_string(ftpPort) +
                         " 没有监听；请查看 logs\\daemon.log 或点“重启服务”");
            } else {
                AddCheck(r, "端口占用", 1,
                         "守护进程当前未运行，FTP 端口 " + std::to_string(ftpPort) +
                         " 空闲；无线 ADB 端口配置 " + std::to_string(adbPort) + " 有效");
            }
        }
    }
    BuildReportText(r);
    return r;
}

// ---------------- 脱敏 ----------------
std::wstring MaskIpv4String(const std::wstring& ip) {
    (void)ip;
    return L"<IP>";
}

void ReplaceAll(std::string& text, const std::string& from, const std::string& to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

bool IsIpDigitChar(char c) {
    return (c >= '0' && c <= '9') || c == '.';
}

bool IsValidIpv4(const std::string& s) {
    int dots = 0, val = 0, digits = 0;
    for (char c : s) {
        if (c == '.') {
            if (digits == 0) return false;
            ++dots; val = 0; digits = 0;
        } else if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            ++digits;
            if (val > 255 || digits > 3) return false;
        } else {
            return false;
        }
    }
    return dots == 3 && digits > 0;
}

std::string MaskIpv4InText(const std::string& in) {
    std::string out;
    size_t i = 0;
    while (i < in.size()) {
        bool boundary = (i == 0) || !(std::isalnum((unsigned char)in[i - 1]) || in[i - 1] == '.');
        if (boundary && in[i] >= '0' && in[i] <= '9') {
            size_t j = i;
            while (j < in.size() && IsIpDigitChar(in[j])) ++j;
            std::string token = in.substr(i, j - i);
            if (IsValidIpv4(token) && token != "127.0.0.1" && token != "0.0.0.0") {
                out += "<IP>";
                i = j;
                continue;
            }
        }
        out.push_back(in[i++]);
    }
    return out;
}

std::string MaskUsersPath(std::string text) {
    // C:\Users\<用户名>\... 或 C:/Users/<用户名>/... -> 用户名替换为 <USER>
    std::string lowText = Lower(text);
    std::string marker = "users\\";
    std::string markerF = "users/";
    size_t pos = 0;
    while (pos < text.size()) {
        size_t a = lowText.find(marker, pos);
        size_t b = lowText.find(markerF, pos);
        size_t hit = std::string::npos;
        const std::string* mk = nullptr;
        if (a != std::string::npos && (b == std::string::npos || a < b)) { hit = a; mk = &marker; }
        else if (b != std::string::npos) { hit = b; mk = &markerF; }
        if (hit == std::string::npos) break;
        size_t nameStart = hit + mk->size();
        // 要求前面有盘符或 users 目录特征，避免误伤普通单词后面的 users
        size_t nameEnd = text.find_first_of("\\/", nameStart);
        if (nameEnd == std::string::npos) break;
        if (nameEnd > nameStart && nameEnd - nameStart < 64) {
            text.replace(nameStart, nameEnd - nameStart, "<USER>");
            lowText.replace(nameStart, nameEnd - nameStart, "<USER>");
            pos = nameStart + 6;
        } else {
            pos = nameEnd + 1;
        }
    }
    return text;
}

bool LooksLikeSerialToken(const std::string& tok) {
    if (tok.size() < 8 || tok.size() > 64) return false;
    if (tok.find('.') != std::string::npos || tok.find(':') != std::string::npos) return false;
    int digits = 0, letters = 0;
    bool allHex = true;
    for (unsigned char c : tok) {
        if (c >= '0' && c <= '9') { ++digits; }
        else if (std::isalpha(c)) {
            ++letters;
            if (!std::isxdigit(c)) allHex = false;
        } else if (c != '-' && c != '_') {
            return false;
        }
    }
    if (digits == 0 || letters == 0) return false;
    if (allHex && digits >= 2) return true;                 // 纯十六进制串号的旧机型
    return digits >= 2 && letters >= 2 && tok.size() >= 10; // 含字母的混合序列号
}

// 日志里的设备串号常见形态：[<已脱敏>] 或 [<已脱敏> 5 Plus]
std::string MaskBracketSerials(const std::string& in) {
    std::string out;
    size_t last = 0;
    size_t pos = 0;
    while ((pos = in.find('[', pos)) != std::string::npos) {
        size_t end = in.find(']', pos + 1);
        if (end == std::string::npos) break;
        size_t ts = pos + 1;
        while (ts < end && (in[ts] == ' ' || in[ts] == '\t')) ++ts;
        size_t te = ts;
        while (te < end && in[te] != ' ' && in[te] != '\t') ++te;
        std::string tok = in.substr(ts, te - ts);
        if (LooksLikeSerialToken(tok)) {
            out.append(in, last, ts - last);
            out += "<SERIAL>";
            last = te;
        }
        pos = end + 1;
    }
    out.append(in, last, in.size() - last);
    return out;
}

// 把日志行里 user=xxx / pwd=xxx 的值脱敏（兼容不在行首的写法）
void MaskInlineField(std::string& s, const std::string& key) {
    std::string low = Lower(s);
    std::string pat = key + "=";
    size_t pos = 0;
    while ((pos = low.find(pat, pos)) != std::string::npos) {
        bool boundary = (pos == 0) || !(std::isalnum((unsigned char)low[pos - 1]) || low[pos - 1] == '_');
        if (!boundary) { pos += pat.size(); continue; }
        size_t vs = pos + pat.size();
        size_t ve = vs;
        while (ve < s.size() && s[ve] != ' ' && s[ve] != '\t' && s[ve] != '\r' && s[ve] != '\n' &&
               s[ve] != ',' && s[ve] != ';') ++ve;
        if (ve > vs) {
            s.replace(vs, ve - vs, "***");
            low.replace(vs, ve - vs, "***");
        }
        pos = vs + 3;
    }
}

// 把 “for user xxx” 这类不带等号的登录名脱敏
void MaskTokenAfter(std::string& s, const std::string& phrase) {
    std::string low = Lower(s);
    std::string pat = Lower(phrase);
    size_t pos = 0;
    while ((pos = low.find(pat, pos)) != std::string::npos) {
        size_t ts = pos + pat.size();
        while (ts < s.size() && (s[ts] == ' ' || s[ts] == '\t')) ++ts;
        size_t te = ts;
        while (te < s.size() && s[te] != ' ' && s[te] != '\t' && s[te] != '\r' && s[te] != '\n') ++te;
        if (te > ts) {
            s.replace(ts, te - ts, "***");
            low.replace(ts, te - ts, "***");
        }
        pos = ts + 3;
    }
}

struct Redactor {
    std::wstring baseDir;
    std::vector<std::string> secrets;
    std::vector<std::string> pcIds;
    std::vector<std::string> serials;

    std::string Redact(const std::string& raw) const {
        std::string s = raw;
        // 去掉可能的 UTF-8 BOM
        if (s.size() >= 3 && (unsigned char)s[0] == 0xEF &&
            (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s.erase(0, 3);
        }
        // 先按行处理 key=value 形式的敏感字段
        std::istringstream in(s);
        std::string line;
        std::string out;
        auto replaceValue = [](std::string& l) {
            size_t eq = l.find('=');
            if (eq == std::string::npos) return;
            std::string key = Upper(Trim(l.substr(0, eq)));
            if (key.find("PASS") != std::string::npos || key.find("SECRET") != std::string::npos ||
                key.find("TOKEN") != std::string::npos || key == "FTP_USER" || key == "PC_ID" ||
                key == "MACHINE_GUID" || key == "PC_NAME" || key == "USER") {
                l = l.substr(0, eq + 1) + "***";
            }
        };
        while (std::getline(in, line)) {
            bool hadCr = !line.empty() && line.back() == '\r';
            if (hadCr) line.pop_back();
            replaceValue(line);
            MaskInlineField(line, "user");
            MaskInlineField(line, "pwd");
            MaskTokenAfter(line, "for user");
            MaskTokenAfter(line, "login user");
            MaskTokenAfter(line, "登录用户");
            out += line;
            if (hadCr) out += '\r';
            out += '\n';
        }
        if (!s.empty() && s.back() != '\n' && out.size() >= 1 && out.back() == '\n') out.pop_back();
        s.swap(out);

        // 精确替换：配置里的密码/用户名、PC_ID、设备序列号
        for (const auto& sec : secrets) {
            if (sec.size() >= 2) ReplaceAll(s, sec, "***");
        }
        for (const auto& id : pcIds) ReplaceAll(s, id, "<PC_ID>");
        for (const auto& sn : serials) {
            if (sn.size() >= 4 && sn != "-") ReplaceAll(s, sn, "<SERIAL>");
        }
        // 历史日志里出现过的旧设备串号（当前状态里已不存在）
        s = MaskBracketSerials(s);
        // 程序根目录与用户目录脱敏
        std::string baseUtf8 = WideToUtf8(baseDir);
        ReplaceAll(s, baseUtf8, "<APP_DIR>");
        std::string baseSlash = baseUtf8;
        std::replace(baseSlash.begin(), baseSlash.end(), '\\', '/');
        ReplaceAll(s, baseSlash, "<APP_DIR>");
        s = MaskUsersPath(s);
        // IP 最后处理，避免先替换影响序列号/IP:port 识别
        s = MaskIpv4InText(s);
        return s;
    }
};

Redactor BuildRedactor(const std::wstring& baseDir) {
    Redactor rd;
    rd.baseDir = baseDir;
    auto cfg = LoadIni(baseDir + L"\\config.ini");
    if (cfg.count("FTP_PASSWORD") && !cfg["FTP_PASSWORD"].empty()) rd.secrets.push_back(cfg["FTP_PASSWORD"]);
    // 默认用户名 anytime 会出现在程序名/路径里，不全局替换（配置行里的 FTP_USER 仍会被逐行脱敏）
    if (cfg.count("FTP_USER") && cfg["FTP_USER"].size() >= 3 && Lower(cfg["FTP_USER"]) != "anytime") {
        rd.secrets.push_back(cfg["FTP_USER"]);
    }
    auto idIni = LoadIni(baseDir + L"\\data\\pc_id.ini");
    if (idIni.count("PC_ID") && !idIni["PC_ID"].empty()) rd.pcIds.push_back(idIni["PC_ID"]);
    if (idIni.count("MACHINE_GUID") && idIni["MACHINE_GUID"].size() >= 8) rd.secrets.push_back(idIni["MACHINE_GUID"]);
    // 当前 Windows 账户名也可能出现在旧日志路径或 FTP 启动记录里
    wchar_t envUser[128] = {0};
    if (GetEnvironmentVariableW(L"USERNAME", envUser, 128) > 0) {
        std::string u = WideToUtf8(envUser);
        if (u.size() >= 2 && u != "Public" && u != "Default")
            rd.secrets.push_back(u);
    }
    wchar_t envProfile[512] = {0};
    if (GetEnvironmentVariableW(L"USERPROFILE", envProfile, 512) > 0) {
        std::string p = WideToUtf8(envProfile);
        size_t sl = p.find_last_of("\\/");
        if (sl != std::string::npos && sl + 1 < p.size()) {
            std::string u = p.substr(sl + 1);
            if (u.size() >= 2 && std::find(rd.secrets.begin(), rd.secrets.end(), u) == rd.secrets.end())
                rd.secrets.push_back(u);
        }
    }
    std::string mounts = ReadFileBytes(baseDir + L"\\data\\mounts_status.txt");
    for (const auto& line : SplitLines(mounts)) {
        size_t p = line.find('|');
        if (p == std::string::npos) continue;
        std::string sn = Trim(line.substr(0, p));
        if (sn.empty() || sn == "-") continue;
        if (std::find(rd.serials.begin(), rd.serials.end(), sn) == rd.serials.end()) rd.serials.push_back(sn);
    }
    return rd;
}

std::string OsVersionText() {
    HKEY key = nullptr;
    std::string product = "Windows";
    std::string build, display;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                      0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        auto readStr = [&](const wchar_t* name) -> std::string {
            wchar_t buf[512] = {0};
            DWORD cb = sizeof(buf) - sizeof(wchar_t);
            DWORD type = 0;
            if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &cb) != ERROR_SUCCESS)
                return std::string();
            if (cb >= sizeof(buf)) return std::string();
            buf[cb / sizeof(wchar_t)] = 0;
            return WideToUtf8(buf);
        };
        std::string p = readStr(L"ProductName");
        if (!p.empty()) product = p;
        build = readStr(L"CurrentBuild");
        display = readStr(L"DisplayVersion");
        if (display.empty()) display = readStr(L"ReleaseId");
        RegCloseKey(key);
    }
    std::string s = product;
    if (!display.empty()) s += " " + display;
    if (!build.empty()) s += " (Build " + build + ")";
    return s;
}

std::string LocalTimeText() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32];
    sprintf(buf, "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

uint32_t Crc32(const std::string& data) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

struct ZipEntry {
    std::string name;
    std::string data;
    uint32_t crc = 0;
    uint32_t offset = 0;
};

void Put16(std::string& out, uint16_t v) {
    out.push_back((char)(v & 0xFF));
    out.push_back((char)((v >> 8) & 0xFF));
}
void Put32(std::string& out, uint32_t v) {
    out.push_back((char)(v & 0xFF));
    out.push_back((char)((v >> 8) & 0xFF));
    out.push_back((char)((v >> 16) & 0xFF));
    out.push_back((char)((v >> 24) & 0xFF));
}

bool WriteZip(const std::wstring& zipPath, const std::vector<ZipEntry>& input, std::string& err) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    uint16_t dosTime = (uint16_t)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    uint16_t dosDate = (uint16_t)(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    std::vector<ZipEntry> entries = input;
    std::string zip;
    for (auto& e : entries) {
        e.crc = Crc32(e.data);
        e.offset = (uint32_t)zip.size();
        Put32(zip, 0x04034b50u);
        Put16(zip, 20);
        Put16(zip, 0x0800);  // UTF-8 names
        Put16(zip, 0);       // store
        Put16(zip, dosTime);
        Put16(zip, dosDate);
        Put32(zip, e.crc);
        Put32(zip, (uint32_t)e.data.size());
        Put32(zip, (uint32_t)e.data.size());
        Put16(zip, (uint16_t)e.name.size());
        Put16(zip, 0);
        zip += e.name;
        zip += e.data;
    }
    uint32_t cdStart = (uint32_t)zip.size();
    for (const auto& e : entries) {
        Put32(zip, 0x02014b50u);
        Put16(zip, 20);
        Put16(zip, 20);
        Put16(zip, 0x0800);
        Put16(zip, 0);
        Put16(zip, dosTime);
        Put16(zip, dosDate);
        Put32(zip, e.crc);
        Put32(zip, (uint32_t)e.data.size());
        Put32(zip, (uint32_t)e.data.size());
        Put16(zip, (uint16_t)e.name.size());
        Put16(zip, 0);
        Put16(zip, 0);
        Put16(zip, 0);
        Put16(zip, 0);
        Put32(zip, 0);
        Put32(zip, e.offset);
        zip += e.name;
    }
    uint32_t cdSize = (uint32_t)zip.size() - cdStart;
    Put32(zip, 0x06054b50u);
    Put16(zip, 0);
    Put16(zip, 0);
    Put16(zip, (uint16_t)entries.size());
    Put16(zip, (uint16_t)entries.size());
    Put32(zip, cdSize);
    Put32(zip, cdStart);
    Put16(zip, 0);

    HANDLE h = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "无法创建诊断包文件（请检查 diagnostics 目录权限）";
        return false;
    }
    size_t pos = 0;
    bool ok = true;
    while (pos < zip.size()) {
        DWORD wr = 0;
        DWORD want = (DWORD)std::min<size_t>(zip.size() - pos, 65536);
        if (!WriteFile(h, zip.data() + pos, want, &wr, nullptr) || wr == 0) { ok = false; break; }
        pos += wr;
    }
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(zipPath.c_str());
        err = "写入诊断包失败（磁盘空间不足或被占用）";
        return false;
    }
    return true;
}

std::string ReadTail(const std::wstring& path, size_t maxBytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0) { CloseHandle(h); return std::string(); }
    uint64_t total = (uint64_t)size.QuadPart;
    uint64_t start = total > maxBytes ? total - maxBytes : 0;
    if (start > 0) {
        LARGE_INTEGER li{};
        li.QuadPart = (LONGLONG)start;
        SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
    }
    size_t want = (size_t)std::min<uint64_t>(total - start, maxBytes);
    std::string data(want, 0);
    DWORD got = 0;
    if (!ReadFile(h, &data[0], (DWORD)data.size(), &got, nullptr)) got = 0;
    CloseHandle(h);
    data.resize(got);
    // 如果是截取的尾部，去掉第一个不完整行
    if (start > 0) {
        size_t nl = data.find('\n');
        if (nl != std::string::npos) data.erase(0, nl + 1);
    }
    return data;
}

std::string WithBom(const std::string& s) {
    return std::string("\xEF\xBB\xBF") + s;
}

} // namespace

Report RunEnvironmentChecks(const std::wstring& baseDir) {
    return BuildChecks(baseDir);
}

ExportResult ExportDiagnosticPackage(const std::wstring& baseDir) {
    ExportResult res;
    Report report = BuildChecks(baseDir);
    Redactor rd = BuildRedactor(baseDir);

    std::wstring diagDir = baseDir + L"\\diagnostics";
    CreateDirectoryW(diagDir.c_str(), nullptr);
    if (!FileExistsW(diagDir)) {
        res.message = "导出失败：无法创建 diagnostics 目录，请检查项目目录写入权限。";
        return res;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32] = {0};
    swprintf(stamp, 32, L"%04d%02d%02d_%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring zipPath = diagDir + L"\\ADB-FTP-PE-Anytime_\u8bca\u65ad\u5305_" + stamp + L".zip";

    auto cfg = LoadIni(baseDir + L"\\config.ini");
    std::string ftpPort = cfg.count("FTP_PORT") ? cfg["FTP_PORT"] : "2121";
    std::string adbPort = cfg.count("PORT") ? cfg["PORT"] : "5555";
    std::string mount = cfg.count("MOUNT") ? cfg["MOUNT"] : "P:";
    std::string root = cfg.count("ROOT") ? cfg["ROOT"] : "/sdcard";

    // 统计设备数量（只输出数量，不把序列号写进摘要）
    int deviceCount = 0;
    {
        std::string mounts = ReadFileBytes(baseDir + L"\\data\\mounts_status.txt");
        std::set<std::string> seen;
        for (const auto& line : SplitLines(mounts)) {
            size_t p = line.find('|');
            if (p == std::string::npos) continue;
            std::string sn = Trim(line.substr(0, p));
            if (!sn.empty() && sn != "-") seen.insert(sn);
        }
        // 只保留最近状态行更准确，但只取数量即可
        deviceCount = (int)seen.size();
    }

    std::ostringstream summary;
    summary << "ADB-FTP PE Anytime 脱敏诊断摘要\r\n";
    summary << "生成时间：" << LocalTimeText() << "\r\n";
    summary << "程序版本：" << ADBFP_VERSION << "\r\n";
    summary << "系统版本：" << OsVersionText() << "\r\n";
    summary << "配置摘要：FTP_PORT=" << (ftpPort.empty() ? "2121" : ftpPort)
            << "，ADB_PORT=" << (adbPort.empty() ? "5555" : adbPort)
            << "，MOUNT=" << mount << "，ROOT=" << root << "\r\n";
    summary << "设备记录数：" << deviceCount << "\r\n";
    summary << "自检结果：正常 " << report.ok << "，提醒 " << report.warn << "，异常 " << report.fail << "\r\n\r\n";
    summary << report.text;

    std::vector<ZipEntry> entries;
    entries.push_back({"summary.txt", WithBom(rd.Redact(summary.str()))});
    entries.push_back({"checks.txt", WithBom(rd.Redact(report.text))});
    std::string daemonLog = rd.Redact(ReadTail(baseDir + L"\\logs\\daemon.log", 160 * 1024));
    if (daemonLog.empty()) daemonLog = "（没有 daemon.log 或文件为空）\r\n";
    entries.push_back({"daemon_log_tail.txt", WithBom(daemonLog)});
    std::string consoleLog = rd.Redact(ReadTail(baseDir + L"\\logs\\console.log", 160 * 1024));
    if (consoleLog.empty()) consoleLog = "（没有 console.log 或文件为空）\r\n";
    entries.push_back({"console_log_tail.txt", WithBom(consoleLog)});
    std::string readme = "本诊断包用于排查问题，内容已自动脱敏：\r\n"
                         "- 不包含 FTP 密码、用户名、IP 地址、设备序列号、PC_ID、机器 GUID。\r\n"
                         "- 日志里的 C:\\Users\\<用户名> 和程序根目录路径已替换为占位符。\r\n"
                         "- 只包含 summary.txt、checks.txt、daemon_log_tail.txt、console_log_tail.txt。\r\n"
                         "- 日志只截取末尾约 160 KB，不包含手机里的文件内容。\r\n";
    entries.push_back({"README.txt", WithBom(readme)});

    std::string err;
    if (!WriteZip(zipPath, entries, err)) {
        res.message = "导出失败：" + err + "。";
        return res;
    }
    res.ok = true;
    res.zipPath = zipPath;
    res.message = "已导出脱敏诊断包：" + WideToUtf8(zipPath) + "\n" + report.text +
                  "包内仅包含自检结果和脱敏后的日志，不含密码、IP、序列号。\n";
    return res;
}

} // namespace AdbfpDiag
