// 主程序私有恢复实现。依赖托盘扫描/可见状态操作，由 app/TrayGroups.cpp 内部包含。
// 只恢复本程序认领的隐藏操作，不批量显示 Windows 原本隐藏的图标。
#pragma once
#include <cerrno>
#include <objbase.h>
static bool RecoveryNumber(const std::wstring& text, uint64_t& value) {
    if (text.empty() || text[0] == L'-')
        return false;
    wchar_t* end = nullptr;
    errno        = 0;
    value        = wcstoull(text.c_str(), &end, 10);
    return errno != ERANGE && end && *end == 0;
}
static bool ReadRecoveryFile(const std::wstring& path, std::vector<Hidden>& records, std::wstring* original = nullptr) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    std::wstring text = ReadText(path);
    if (original)
        *original = text;
    text = Trim(text);
    if (!text.empty() && text[0] == 0xfeff)
        text.erase(0, 1);
    if (text.empty())
        return false;
    bool ini = text[0] == L'[' || text[0] == L';';
    // 恢复文件必须同时具备完整的运行时身份和原显隐状态。旧版 TSV 也需要进程启动时间。
    PortableIni::Entries fields;
    std::wstring         section;
    int                  version = 0;
    auto                 finish  = [&] {
        if (section.find(L"[icon") != 0)
            return true;
        uint64_t pid, started, owner, id, wasHidden, toolbar = 0, callback = 0;
        auto     read = [&](const wchar_t* key, uint64_t& out) { return RecoveryNumber(fields[key], out); };
        if (!read(L"processid", pid) || !pid || pid > MAXDWORD || !read(L"processstarted", started) || !started || !read(L"ownerwindow", owner) ||
            !owner || !read(L"iconid", id) || id > MAXDWORD || !read(L"washidden", wasHidden) || wasHidden > 1 ||
            (fields.count(L"toolbar") && !read(L"toolbar", toolbar)) ||
            (fields.count(L"callback") && (!read(L"callback", callback) || callback > MAXDWORD)) || (version == 3) != bool(fields.count(L"guid")))
            return false;
        HWND   window = TrayOwner(owner);
        Hidden h{(HWND)(ULONG_PTR)toolbar, {(DWORD)pid, started, window, (UINT)id},
                 bool(wasHidden),          fields[L"path"],
                 fields[L"class"],         (UINT)callback};
        auto&  guid = fields[L"guid"];
        h.usesGuid  = !guid.empty();
        GUID empty{};
        if (h.usesGuid && (FAILED(CLSIDFromString((L"{" + guid + L"}").c_str(), &h.guid)) || IsEqualGUID(h.guid, empty)))
            return false;
        records.push_back(std::move(h));
        return true;
    };
    bool valid = true;
    PortableIni::Lines(text, [&](const auto& name, const auto& line, bool header, size_t, size_t) {
        if (!valid || line.empty() || line[0] == L';' || line[0] == L'#')
            return;
        if (!ini) {
            std::vector<uint64_t> values;
            for (size_t at = 0; at < line.size();) {
                auto tab = line.find(L'\t', at);
                if (!RecoveryNumber(line.substr(at, tab - at), values.emplace_back())) {
                    valid = false;
                    return;
                }
                if (tab == line.npos)
                    break;
                at = tab + 1;
            }
            if (values.size() < 4 || values[2] > MAXDWORD || values[1] > MAXDWORD) {
                valid = false;
                return;
            }
            HWND            window = TrayOwner(values[0]);
            UINT            id     = (UINT)values[1];
            RuntimeIdentity runtime{(DWORD)values[2], values[3], window, id};
            valid = runtime.Valid();
            if (valid)
                records.push_back({values.size() > 4 ? (HWND)(ULONG_PTR)values[4] : nullptr, runtime});
        } else if (header) {
            valid   = finish();
            section = name;
            fields.clear();
        } else {
            auto eq = line.find(L'=');
            if (eq == line.npos) {
                valid = false;
                return;
            }
            auto key = Lower(Trim(line.substr(0, eq))), value = Trim(line.substr(eq + 1));
            if (section == L"[recovery]") {
                if (key == L"version")
                    version = value == L"3" ? 3 : value == L"2" ? 2 : 0;
            } else if (section.find(L"[icon") == 0) {
                valid = fields.emplace(key, value).second;
            } else
                valid = false;
        }
    });
    return valid && (!ini || (version && finish()));
}
static bool RecoveryResult(bool ok, const wchar_t* error) {
    app.recovery.healthy = ok;
    if (!ok)
        LogError(error);
    return ok;
}
static bool ImportRecovery(std::wstring* original = nullptr) {
    // 两份文件都通过校验后才合并，避免将不完整的恢复记录写回磁盘。
    auto&               journal = app.recovery;
    std::vector<Hidden> records;
    if (!ReadRecoveryFile(journal.path, records, original) || (journal.HasLegacy() && !ReadRecoveryFile(journal.legacyPath, records)))
        return RecoveryResult(false, L"恢复记录无法完整读取，已保留文件并暂停新的隐藏操作");
    for (auto& entry : records)
        if (std::none_of(journal.records.begin(), journal.records.end(), [&](auto& r) { return r.runtime == entry.runtime; }))
            journal.records.push_back(std::move(entry));
    journal.healthy = true;
    return true;
}
static bool WriteRecovery(bool reuseUnchanged = false, const std::wstring* original = nullptr) {
    auto& journal = app.recovery;
    auto  remove  = [](const std::wstring& path) { return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND; };
    if (journal.records.empty())
        return RecoveryResult(remove(journal.path) && (!journal.HasLegacy() || remove(journal.legacyPath)), L"恢复记录无法清理，文件已保留");
    std::wstring text = L"; TrayGroups recovery ownership journal. Do not delete while icons are "
                        L"hidden.\r\n[Recovery]\r\nVersion=3\r\n";
    for (size_t n = 0; n < journal.records.size(); n++) {
        const auto& h = journal.records[n];
        text += L"\r\n[Icon" + Number(n + 1) + L"]\r\nPath=" + Escape(h.path) + L"\r\nClass=" + Escape(h.ownerClass) + L"\r\nProcessId=" +
                Number(h.runtime.pid) + L"\r\nProcessStarted=" + Number(h.runtime.started) + L"\r\nOwnerWindow=" +
                Number((ULONG_PTR)h.runtime.owner) + L"\r\nIconId=" + Number(h.runtime.id) + L"\r\nCallback=" + Number(h.callback) + L"\r\nToolbar=" +
                Number((ULONG_PTR)h.toolbar) + L"\r\nWasHidden=" + Number(h.originalHidden) + L"\r\nGuid=" + (h.usesGuid ? GuidKey(h.guid) : L"") +
                L"\r\n";
    }
    // 例行刷新可复用已落盘的同一份记录。首次隐藏仍走完整的持久化流程。
    bool legacy = journal.HasLegacy() && GetFileAttributesW(journal.legacyPath.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (reuseUnchanged && !legacy && (original ? *original == text : ReadText(journal.path) == text))
        return true;
    return RecoveryResult(PortableIni::Save(journal.path, text) && (!legacy || remove(journal.legacyPath)), L"恢复记录落盘失败，已暂停新的隐藏操作");
}
static bool RecoveryMatches(const Hidden& record, const TrayItem& item) {
    return record.runtime == item.runtime && (record.path.empty() || Lower(record.path) == Lower(item.path)) &&
           (record.ownerClass.empty() || StableClass(record.ownerClass) == StableClass(item.ownerClass)) &&
           (!record.callback || record.callback == item.callback) &&
           (!item.addressKnown || (record.usesGuid == item.usesGuid && (!record.usesGuid || IsEqualGUID(record.guid, item.guid))));
}
static bool RecoveryStillHidden(const Hidden& record, const std::vector<TrayItem>& live) {
    bool found = false;
    for (const auto& item : live)
        if (RecoveryMatches(record, item)) {
            found = true;
            if (item.state & TBSTATE_HIDDEN)
                return true;
        }
    return !found && RuntimeAlive(record.runtime);
}
// 退出、恢复全部、取消分组共用同一流程。操作前后各扫描一次，
// 只把最终仍然隐藏或暂时找不到的存活图标留给下次重试。
static std::vector<Hidden> RestoreBatch(const std::vector<Hidden>& records) {
    if (records.empty())
        return {};
    auto current = ReadTrayLocations();
    for (const auto& record : records) {
        if (record.originalHidden)
            continue; // This icon was already hidden before us.
        for (const auto& item : current)
            if (RecoveryMatches(record, item) && (item.state & TBSTATE_HIDDEN)) {
                bool restored = RequestVisibility(item, false);
                DebugLog::Write(L"RESTORE requested owner=" + Number((ULONG_PTR)item.owner) + L" id=" + Number(item.id) + L" accepted=" +
                                Number(restored));
                break;
            }
    }
    current = ReadTrayLocations();
    std::vector<Hidden> pending;
    for (const auto& record : records) {
        if (record.originalHidden)
            continue;
        if (RecoveryStillHidden(record, current))
            pending.push_back(record);
        else
            for (auto& item : app.icons)
                if (RecoveryMatches(record, item))
                    item.state &= ~TBSTATE_HIDDEN;
    }
    return pending;
}
static void RestoreHidden() {
    if (!ImportRecovery() || app.recovery.records.empty())
        return;
    auto       pending   = RestoreBatch(app.recovery.records);
    const auto resolved  = app.recovery.records.size() - pending.size();
    app.recovery.records = std::move(pending);
    WriteRecovery();
    DebugLog::Write(L"RESTORE verified resolved=" + Number(resolved) + L" pending=" + Number(app.recovery.records.size()));
}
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
static bool RetryRestore() {
    for (unsigned attempt = 0; attempt < 15; ++attempt) {
        RestoreHidden();
        if (!app.recovery.healthy || app.recovery.records.empty())
            return app.recovery.healthy && app.recovery.records.empty();
        Sleep(150);
    }
    return false;
}
static void PrepareRuntimeFiles() {
    auto directory    = AppPaths::Prepare(app.root);
    app.recovery.path = directory + L"\\restore-icons.ini";
    DebugLog::Initialize(directory);
}
static void MigrateLegacyRecovery() {
    // 分别合并两种旧记录，只有新记录完整落盘后才删除对应的旧文件。
    for (auto name : {L"\\restore-icons.ini", L"\\restore-icons.tsv"}) {
        app.recovery.legacyPath = app.root + name;
        if (app.recovery.legacyPath == app.recovery.path || GetFileAttributesW(app.recovery.legacyPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        if (!ImportRecovery() || !WriteRecovery())
            return;
    }
    app.recovery.legacyPath.clear();
}

static std::wstring GuardReadyName(DWORD pid, uint64_t started) {
    return L"Local\\Crli.TrayGroups.RecoveryReady." + Number(pid) + L"." + Number(started);
}
static bool EnsureRecoveryGuard() {
    // 第一次隐藏前握手，保证主进程被单独强制结束时仍有独立进程接手恢复。
#ifdef NATIVE_TEST_BUILD
    return true; // Production process supervision is exercised separately.
#else
    if (app.recovery.guard && WaitForSingleObject(app.recovery.guard, 0) == WAIT_TIMEOUT)
        return true;
    app.recovery.guard              = nullptr;
    DWORD                 pid       = GetCurrentProcessId();
    uint64_t              started   = ProcessStart(GetCurrentProcess());
    std::wstring          readyName = GuardReadyName(pid, started);
    NativeHandles::Handle ready(CreateEventW(nullptr, TRUE, FALSE, readyName.c_str()));
    if (!ready)
        return false;
    auto args          = L"--recovery-watch " + Number(pid) + L" " + Number(started) + L" \"" + app.recovery.path + L"\"";
    app.recovery.guard = LaunchProcess(ExePath(), args, app.root, true);
    bool ok = app.recovery.guard && WaitForSingleObject(ready, 3000) == WAIT_OBJECT_0 && WaitForSingleObject(app.recovery.guard, 0) == WAIT_TIMEOUT;
    DebugLog::Write(L"RECOVERY guard ready=" + Number(ok));
    if (!ok)
        LogError(L"恢复看护未就绪，本次不会隐藏图标");
    return ok;
#endif
}
static int RunRecoveryWatch(const std::wstring& arguments) {
    // 看护不初始化界面或截图，只等待指定主进程；恢复时用实例互斥量避免更新竞态。
    size_t first = arguments.find(L' '), second = arguments.find(L' ', first == std::wstring::npos ? first : first + 1);
    if (first == std::wstring::npos || second == std::wstring::npos)
        return 2;
    uint64_t pidValue = 0, started = 0;
    if (!RecoveryNumber(arguments.substr(0, first), pidValue) || pidValue > MAXDWORD ||
        !RecoveryNumber(arguments.substr(first + 1, second - first - 1), started))
        return 2;
    std::wstring quoted = Trim(arguments.substr(second + 1));
    if (quoted.size() < 3 || quoted.front() != L'"' || quoted.back() != L'"')
        return 2;
    app.recovery.path = quoted.substr(1, quoted.size() - 2);
    app.root          = app.recovery.path.substr(0, app.recovery.path.find_last_of(L'\\'));
    DebugLog::Initialize(app.root);
    DWORD pid = (DWORD)pidValue;
    DebugLog::Write(L"RECOVERY guard started owner=" + Number(pid) + L" journal=" + app.recovery.path);
    NativeHandles::Handle parent(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!parent || ProcessStart(parent) != started)
        return 2;
    NativeHandles::Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, GuardReadyName(pid, started).c_str()));
    if (!ready)
        return 2;
    SetEvent(ready);
    ready.Reset();
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    WaitForSingleObject(parent, INFINITE);
    parent.Reset();
    InstanceLock gate(10000);
    if (!gate.acquired)
        return 3;
    DebugLog::Write(L"RECOVERY guard observed parent exit pid=" + Number(pid));
    bool ok = RetryRestore();
    DebugLog::Write(L"RECOVERY guard finished pending=" + Number(app.recovery.records.size()));
    return ok ? 0 : 1;
}
