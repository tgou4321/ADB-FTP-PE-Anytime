#ifndef ANYTIME_MOUNT_MANAGER_H
#define ANYTIME_MOUNT_MANAGER_H

#include "common.h"
#include <set>

class MountManager {
public:
    MountManager(const Config& cfg, const std::wstring& rootDir);
    ~MountManager();

    void CleanupOldChildren();
    void RunLoop();
    void Shutdown();

private:
    struct RawDevice {
        std::string serial;
        std::string state;
        std::string model;
        bool network = false;
    };
    struct InfoCache {
        std::wstring hwSerial;
        std::wstring label;
        bool resolved = false;
        ULONGLONG lastTry = 0;
    };
    struct Group {
        std::wstring key;       // lowercase identity key
        std::wstring hwDisplay;
        std::wstring label;
        std::wstring model;
        RawDevice chosen;
        bool usb = false;
        std::vector<RawDevice> endpoints;
    };
    struct Desired {
        std::wstring key;
        std::wstring hwDisplay;
        std::wstring label;
        std::wstring model;
        std::string serialAdb;
        std::wstring mount;
    };
    struct ChildProc {
        HANDLE process = NULL;
        std::wstring key;
        std::wstring mount;
        std::string serialAdb;
        std::wstring label;
        ULONGLONG startMs = 0;
        ULONGLONG lastIoRead = 0;
        ULONGLONG lastIoWrite = 0;
        ULONGLONG lastActiveMs = 0;
        bool mounted = false;
    };

    void Step();
    std::vector<RawDevice> GetAdbDevices();
    InfoCache QueryDeviceInfo(const RawDevice& dev, bool force);
    std::wstring FormatDeviceLabel(const std::wstring& name);
    std::vector<Group> BuildGroups(const std::vector<RawDevice>& online);
    bool IsManaged(const Group& g);
    bool EnsureMappings(std::vector<Group>& groups);
    std::wstring AllocateLetter(const std::wstring& exclude);
    bool IsLetterUsed(const std::wstring& letter);
    bool StartChild(const Group& g, const std::wstring& mount, ChildProc& out);
    bool ChildDriveBusy(ChildProc& c, ULONGLONG now);
    void WriteRenameState(const std::wstring& phase, const std::wstring& drive, const std::wstring& name);
    void TerminateChild(ChildProc& c, bool notify);
    void LoadMappings();
    void SaveMappings();
    void LoadDriveNames();
    void LoadEndpoints();
    void SaveEndpoints();
    void AddEndpoint(const std::string& ep, bool& changed);
    bool TryConnectEndpoint(const std::string& ep);
    bool TrySavedEndpoints(const std::set<std::string>& onlineSerials);
    bool TryMdns(const std::set<std::string>& onlineSerials);
    bool TryLanScan(const std::set<std::string>& onlineSerials);
    void WriteStatus(const std::vector<std::string>& lines);
    void SaveChildrenFile();
    void ClearChildrenFile();
    bool EnsureRuntime(const std::wstring& runtimeDir, const std::wstring& label);
    bool PatchDllLabel(const std::wstring& dllPath, const std::wstring& label);

    Config cfg_;
    std::wstring rootDir_;
    std::wstring dataDir_;
    std::wstring logsDir_;
    std::wstring adbPath_;
    std::wstring driveDir_;
    std::wstring runtimeRoot_;
    std::wstring dotnetRoot_;

    std::map<std::wstring, std::wstring> mappings_;
    std::map<std::wstring, std::wstring> driveNames_;
    bool mappingsDirty_ = false;
    std::vector<std::string> endpoints_;
    std::map<std::wstring, InfoCache> infoCache_;
    std::map<std::wstring, ChildProc> children_;
    std::map<std::wstring, int> conflictCounts_;
    std::set<std::wstring> renameDeferLogged_;
    std::wstring renamePhase_;
    ULONGLONG renameDoneAt_ = 0;
    std::string lastStatus_;
    ULONGLONG lastEndpointTry_ = 0;
    ULONGLONG lastMdns_ = 0;
    ULONGLONG lastLanScan_ = 0;
    int lastOnlineCount_ = 0;
};

#endif