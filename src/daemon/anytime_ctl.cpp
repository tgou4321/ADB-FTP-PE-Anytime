#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdlib>
#include <iostream>

#include "generated_version.h"

#pragma comment(lib, "ws2_32.lib")

namespace {

const wchar_t* kPipeName = L"\\\\.\\pipe\\AdbFtpPeAnytime_Daemon_byTuGou";

std::wstring ToUpperW(std::wstring s) {
    for (auto& c : s) if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
    return s;
}

std::string TrimA(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

// returns 0=OK, 1=error, 2=daemon not running
int SendPipeCommand(const std::wstring& cmd) {
    if (!WaitNamedPipeW(kPipeName, 1200)) return 2;
    HANDLE h = CreateFileW(kPipeName, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 2;
    std::string msg;
    for (wchar_t c : cmd) msg.push_back((char)c);
    msg += "\n";
    DWORD wr = 0;
    if (!WriteFile(h, msg.data(), (DWORD)msg.size(), &wr, NULL)) {
        CloseHandle(h);
        return 1;
    }
    char buf[1024];
    DWORD got = 0;
    bool hasData = false;
    for (int i = 0; i < 300; ++i) {
        DWORD avail = 0;
        if (PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            hasData = true;
            break;
        }
        Sleep(20);
    }
    std::string resp;
    if (hasData && ReadFile(h, buf, sizeof(buf), &got, NULL) && got > 0) resp.assign(buf, got);
    CloseHandle(h);
    if (resp.rfind("OK", 0) == 0) return 0;
    return 1;
}

bool TcpOpenA(const char* host, int port, int timeoutMs) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = inet_addr(host);
    if (addr.sin_addr.s_addr == INADDR_NONE) {
        closesocket(s);
        return false;
    }
    int rc = connect(s, (sockaddr*)&addr, sizeof(addr));
    bool ok = false;
    if (rc == 0) {
        ok = true;
    } else {
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS) {
            fd_set wfds, efds;
            FD_ZERO(&wfds);
            FD_ZERO(&efds);
            FD_SET(s, &wfds);
            FD_SET(s, &efds);
            timeval tv;
            tv.tv_sec = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;
            int sel = select(0, NULL, &wfds, &efds, &tv);
            if (sel > 0 && FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds)) {
                int err = 0, optlen = sizeof(err);
                getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &optlen);
                ok = (err == 0);
            }
        }
    }
    closesocket(s);
    return ok;
}

} // namespace

int main() {
    int argc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (wargv) {
        for (int i = 0; i < argc; ++i) args.push_back(wargv[i]);
        LocalFree(wargv);
    }
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    int rc = 1;
    for (size_t i = 1; i < args.size(); ++i) {
        std::wstring a = args[i];
        if (a == L"--ping") {
            rc = SendPipeCommand(L"PING") == 0 ? 0 : 1;
            break;
        }
        if (a == L"--stop-ftp") {
            int r = SendPipeCommand(L"STOP_FTP");
            rc = (r == 0) ? 0 : (r == 2 ? 2 : 1);
            break;
        }
        if (a == L"--start-ftp") {
            int r = SendPipeCommand(L"START_FTP");
            rc = (r == 0) ? 0 : (r == 2 ? 2 : 1);
            break;
        }
        if (a == L"--shutdown") {
            int r = SendPipeCommand(L"SHUTDOWN");
            rc = (r == 0) ? 0 : (r == 2 ? 2 : 1);
            break;
        }
        if (a == L"--reload-ftp-auth") {
            int r = SendPipeCommand(L"RELOAD_FTP_AUTH");
            rc = (r == 0) ? 0 : (r == 2 ? 2 : 1);
            break;
        }
        if (a == L"--rescan") {
            int r = SendPipeCommand(L"RESCAN_DEVICES");
            rc = (r == 0) ? 0 : (r == 2 ? 2 : 1);
            break;
        }
        if (a == L"--wait-ready") {
            int secs = 15;
            if (i + 1 < args.size()) secs = _wtoi(args[i + 1].c_str());
            if (secs < 1) secs = 1;
            ULONGLONG end = GetTickCount64() + (ULONGLONG)secs * 1000ULL;
            rc = 1;
            while (GetTickCount64() < end) {
                if (SendPipeCommand(L"PING") == 0) { rc = 0; break; }
                Sleep(200);
            }
            break;
        }
        if (a == L"--check-port") {
            int port = (i + 1 < args.size()) ? _wtoi(args[i + 1].c_str()) : 0;
            rc = (port >= 1 && port <= 65535 && TcpOpenA("127.0.0.1", port, 500)) ? 0 : 1;
            break;
        }
        if (a == L"--version") {
            std::cout << "ADB-FTP PE Anytime Ctl v" << ADBFP_VERSION << std::endl;
            rc = 0;
            break;
        }
    }
    WSACleanup();
    return rc;
}