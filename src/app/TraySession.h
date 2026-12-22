#pragma once
#include "../tray/TrayIdentity.h"

struct RecoveryState {
    std::wstring          path, legacyPath;
    std::vector<Hidden>   records;
    NativeHandles::Handle guard;
    bool                  healthy = true;
    bool                  HasLegacy() const { return !legacyPath.empty() && legacyPath != path; }
};

// 常驻进程、独立恢复和测试各自持有会话。扫描与恢复无需创建主窗口。
struct TraySession {
    // 退出期间等待截图与恢复结束，销毁窗口时禁止再次折叠。
    enum class Phase { Running, Stopping, Destroying };
    Phase    phase           = Phase::Running;
    unsigned restoreAttempts = 0;
    void     SetPhase(Phase next) {
        phase           = next;
        restoreAttempts = 0;
    }
    TrayIdentity::Grouping rules;
    std::vector<TrayItem>  icons;
    RecoveryState          recovery;
    std::wstring           root, ini, lastError;
    void                   LogError(const std::wstring& message);
    std::vector<TrayItem>  ScanIcons(bool images, HWND exclude = nullptr) const;
    std::vector<TrayItem>  ReadTray(bool images = true, HWND exclude = nullptr);
    void                   ResolveAndRefine(const std::vector<TrayItem>& previous, std::vector<TrayItem>& current);
    bool                   OwnsHidden(const TrayItem& item) const;
    bool                   RestoreUnassigned();
    void                   FoldAssigned(bool recoveryLoaded = false);
    bool                   NeedsReFoldScan() const;
    bool                   WriteRecovery(bool reuseUnchanged = false, const std::wstring* original = nullptr);
    void                   RestoreHidden();
    bool                   RetryRestore();
    void                   MigrateLegacyRecovery();
    bool                   EnsureRecoveryGuard();
    int                    RunRecoveryWatch(const std::wstring& arguments);

  private:
    bool                RecoveryResult(bool ok, const wchar_t* error);
    bool                ImportRecovery(std::wstring* original = nullptr);
    std::vector<Hidden> RestoreBatch(const std::vector<Hidden>& records);
    static bool         RecoveryStillHidden(const Hidden& record, const std::vector<TrayItem>& live);
};
bool ReadRecoveryFile(const std::wstring& path, std::vector<Hidden>& records, std::wstring* original = nullptr);
// 常驻实例、独立恢复和看护共用同一把锁，防止交接时并发改写恢复文件。
class InstanceLock {
    NativeHandles::Handle mutex{CreateMutexW(nullptr, FALSE, L"Local\\Crli.TrayGroups.Native.Instance")};

  public:
    bool acquired;
    explicit InstanceLock(DWORD timeout) {
        DWORD result = mutex ? WaitForSingleObject(mutex, timeout) : WAIT_FAILED;
        acquired     = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~InstanceLock() {
        if (acquired)
            ReleaseMutex(mutex);
    }
};
