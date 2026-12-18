#ifndef ANYTIME_FTP_SERVER_H
#define ANYTIME_FTP_SERVER_H

#include "common.h"
#include <set>
#include <thread>

class FtpServer {
public:
    FtpServer(const Config& cfg, const std::wstring& sharedRoot, const std::wstring& dataDir);
    ~FtpServer();

    bool Start();
    void Stop();
    bool IsRunning() const { return running_.load(); }
    int Port() const { return port_; }

    const Config& Cfg() const { return cfg_; }
    const std::wstring& SharedRoot() const { return sharedRoot_; }

    void EnsureDriveLinks();

private:
    void AcceptLoop();
    void HandleClient(SOCKET s);
    void WriteInfoFile();
    void RemoveClient(SOCKET s);
    void ClientFinished();

    Config cfg_;
    std::wstring sharedRoot_;
    std::wstring dataDir_;
    int port_ = 2121;
    SOCKET listenSock_ = INVALID_SOCKET;
    std::thread acceptThread_;
    std::atomic<bool> running_{false};
    std::mutex clientsMutex_;
    std::set<SOCKET> clients_;
    std::atomic<int> activeClients_{0};
};

#endif