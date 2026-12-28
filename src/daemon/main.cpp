#include "common.h"
#include "ftp_server.h"
#include "mount_manager.h"

#include <thread>
#include <chrono>
#include <vector>

namespace {

std::mutex g_ftpCtlMutex;
FtpServer* g_ftpSrv = nullptr;
bool g_ftpDesired = true;

bool ControlStartFtp() {
    std::lock_guard<std::mutex> lk(g_ftpCtlMutex);
    g_ftpDesired = true;
    if (!g_ftpSrv) return false;
    if (g_ftpSrv->IsRunning()) return true;
    return g_ftpSrv->Start();
}

bool ControlStopFtp() {
    std::lock_guard<std::mutex> lk(g_ftpCtlMutex);
    g_ftpDesired = false;
    if (g_ftpSrv) g_ftpSrv->Stop();
    return true;
}

// Returns: 0=OK, 1=error, 2=daemon not running
int SendPipeCommand(const std::wstring& cmd, std::wstring* responseOut = nullptr) {
    if (!WaitNamedPipeW(g_pipeName.c_str(), 1200)) return 2;
    HANDLE h = CreateFileW(g_pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 2;
    std::string msg = WideToUtf8(cmd + L"\n");
    DWORD wr = 0;
    if (!WriteFile(h, msg.data(), (DWORD)msg.size(), &wr, NULL)) {
        CloseHandle(h);
        return 1;
    }
    char buf[1024];
    DWORD got = 0;
    std::string resp;
    if (ReadFile(h, buf, sizeof(buf), &got, NULL) && got > 0) resp.assign(buf, got);
    CloseHandle(h);
    if (responseOut) *responseOut = Utf8ToWide(resp);
    if (resp.rfind("OK", 0) == 0) return 0;
    return 1;
}

void PipeServerLoop() {
    while (!g_shutdownRequested.load()) {
        HANDLE h = CreateNamedPipeW(
            g_pipeName.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(200);
            continue;
        }
        BOOL connected = ConnectNamedPipe(h, NULL);
        if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) {
            CloseHandle(h);
            continue;
        }
        char buf[512];
        memset(buf, 0, sizeof(buf));
        DWORD got = 0;
        if (ReadFile(h, buf, sizeof(buf) - 1, &got, NULL) && got > 0) {
            std::string cmd = ToUpperA(TrimA(std::string(buf, got)));
            std::string reply = "ERR unknown command";
            if (cmd == "PING") {
                reply = "OK PONG";
            } else if (cmd == "STOP_FTP") {
                ControlStopFtp();
                reply = "OK STOPPED";
            } else if (cmd == "START_FTP") {
                reply = ControlStartFtp() ? "OK STARTED" : "ERR START_FAILED";
            } else if (cmd == "SHUTDOWN") {
                reply = "OK SHUTDOWN";
                g_shutdownRequested.store(true);
                SetEvent(g_wakeEvent);
            }
            DWORD wr = 0;
            WriteFile(h, reply.data(), (DWORD)reply.size(), &wr, NULL);
            FlushFileBuffers(h);
        }
        DisconnectNamedPipe(h);
        CloseHandle(h);
    }
}

std::wstring ParentDir(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    if (p == std::wstring::npos) return path;
    if (p == 2 && path[1] == L':') return path.substr(0, 3);
    if (p == 0) return path.substr(0, 1);
    return path.substr(0, p);
}

std::wstring BaseNameW(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    if (p == std::wstring::npos) return path;
    return path.substr(p + 1);
}

std::wstring GetModuleDirW() {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetModuleFileNameW(NULL, buf.data(), (DWORD)buf.size());
    buf.resize(n);
    return ParentDir(std::wstring(buf.begin(), buf.end()));
}

int RunDaemon(const std::wstring& rootOverride) {
    g_exeDir = GetModuleDirW();
    g_rootDir = rootOverride;
    if (g_rootDir.empty()) {
        if (IEqualsW(BaseNameW(g_exeDir), L"bin")) g_rootDir = ParentDir(g_exeDir);
        else g_rootDir = g_exeDir;
    }
    InitLogging(g_rootDir);

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\AdbFtpPeAnytime_Daemon_byTuGou");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    g_wakeEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    Config cfg;
    std::wstring cfgPath = JoinPathW(g_rootDir, L"config.ini");
    if (!LoadConfigW(cfgPath, cfg)) {
        LogW(L"config.ini not found, using defaults");
    }
    LogW(L"daemon starting root=" + g_rootDir + L" ftp_port=" + std::to_wstring(cfg.ftpPort) +
         L" adb_port=" + std::to_wstring(cfg.port) + L" manageAll=" + (cfg.manageAll ? L"1" : L"0"));

    std::wstring dataDir = JoinPathW(g_rootDir, L"data");
    std::wstring pcDir = JoinPathW(g_rootDir, L"\u7535\u8111\u7aef");
    std::wstring sharedRoot = JoinPathW(pcDir, L"\u7535\u8111FTP\u5171\u4eab\u7a7a\u95f4");
    EnsureDirTreeW(dataDir);
    EnsureDirTreeW(sharedRoot);

    MountManager manager(cfg, g_rootDir);
    manager.CleanupOldChildren();
    WriteFileAllW(JoinPathW(dataDir, L"mounts_status.txt"), "|-|-|starting");

    FtpServer ftp(cfg, sharedRoot, dataDir);
    ftp.EnsureDriveLinks();
    {
        std::lock_guard<std::mutex> lk(g_ftpCtlMutex);
        g_ftpSrv = &ftp;
        g_ftpDesired = true;
        ftp.Start();
    }

    std::thread pipeThread(PipeServerLoop);
    pipeThread.detach();
    std::thread mountThread([&manager]() { manager.RunLoop(); });

    ULONGLONG lastRetry = 0;
    ULONGLONG lastLinks = 0;
    while (!g_shutdownRequested.load()) {
        ULONGLONG now = GetTickCount64();
        if (now - lastLinks >= 15000) {
            lastLinks = now;
            ftp.EnsureDriveLinks();
        }
        if (now - lastRetry >= 5000) {
            lastRetry = now;
            bool desired = false;
            {
                std::lock_guard<std::mutex> lk(g_ftpCtlMutex);
                desired = g_ftpDesired;
                if (desired && g_ftpSrv && !g_ftpSrv->IsRunning()) {
                    g_ftpSrv->Start();
                }
            }
        }
        Sleep(200);
    }

    {
        std::lock_guard<std::mutex> lk(g_ftpCtlMutex);
        g_ftpDesired = false;
        ftp.Stop();
        g_ftpSrv = nullptr;
    }
    if (mountThread.joinable()) mountThread.join();
    LogW(L"daemon stopped");
    if (g_wakeEvent) CloseHandle(g_wakeEvent);
    g_wakeEvent = NULL;
    if (mutex) CloseHandle(mutex);
    return 0;
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (argv) {
        for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
        LocalFree(argv);
    }

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    std::wstring rootOverride;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& a = args[i];
        if (a == L"--root" && i + 1 < args.size()) {
            rootOverride = args[++i];
            continue;
        }
        if (a == L"--stop-ftp") {
            int r = SendPipeCommand(L"STOP_FTP");
            WSACleanup();
            return r == 0 ? 0 : (r == 2 ? 2 : 1);
        }
        if (a == L"--start-ftp") {
            int r = SendPipeCommand(L"START_FTP");
            WSACleanup();
            return r == 0 ? 0 : (r == 2 ? 2 : 1);
        }
        if (a == L"--shutdown") {
            int r = SendPipeCommand(L"SHUTDOWN");
            WSACleanup();
            return r == 0 ? 0 : (r == 2 ? 2 : 1);
        }
        if (a == L"--ping") {
            int r = SendPipeCommand(L"PING");
            WSACleanup();
            return r == 0 ? 0 : 1;
        }
        if (a == L"--wait-ready") {
            int secs = 15;
            if (i + 1 < args.size()) secs = _wtoi(args[i + 1].c_str());
            if (secs < 1) secs = 1;
            ULONGLONG end = GetTickCount64() + (ULONGLONG)secs * 1000ULL;
            while (GetTickCount64() < end) {
                if (SendPipeCommand(L"PING") == 0) { WSACleanup(); return 0; }
                Sleep(250);
            }
            WSACleanup();
            return 1;
        }
        if (a == L"--check-port") {
            int port = (i + 1 < args.size()) ? _wtoi(args[i + 1].c_str()) : 0;
            bool ok = (port >= 1 && port <= 65535) && TcpOpenA("127.0.0.1", port, 500);
            WSACleanup();
            return ok ? 0 : 1;
        }
        if (a == L"--version") {
            WSACleanup();
            return 0;
        }
    }

    int rc = RunDaemon(rootOverride);
    WSACleanup();
    return rc;
}