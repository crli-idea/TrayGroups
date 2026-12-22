#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../config/PortableIni.h"
#include "../explorer/TrayAccess.h"
#include "TraySession.h"
#include <cerrno>
#include <objbase.h>

using namespace TraySupport;
using namespace TrayIdentity;
using Explorer::RequestVisibility;

static bool RecoveryNumber(const std::wstring& text, uint64_t& value) {
    if (text.empty() || text[0] == L'-')
        return false;
    wchar_t* end = nullptr;
    errno        = 0;
    value        = wcstoull(text.c_str(), &end, 10);
    return errno != ERANGE && end && *end == 0;
}
// 旧 TSV 也必须提供进程创建时间。附加列仍逐一校验，防止读入截断的记录。
static bool ReadLegacyIcon(const std::wstring& line, Hidden& icon) {
    std::vector<uint64_t> values;
    for (size_t at = 0; at < line.size();) {
        auto tab = line.find(L'\t', at);
        if (!RecoveryNumber(line.substr(at, tab - at), values.emplace_back()))
            return false;
        if (tab == line.npos)
            break;
        at = tab + 1;
    }
    if (values.size() < 4 || values[2] > MAXDWORD || values[1] > MAXDWORD)
        return false;
    icon.runtime = {(DWORD)values[2], values[3], TrayOwner(values[0]), (UINT)values[1]};
    return icon.runtime.Valid();
}
// 版本 3 中空 Guid 表示按窗口寻址，缺少 Guid 则说明记录不完整。
static bool ReadIcon(PortableIni::Entries& fields, int version, Hidden& icon) {
    uint64_t pid, started, owner, id, wasHidden, toolbar = 0, callback = 0;
    auto     read = [&](const wchar_t* key, uint64_t& out) { return RecoveryNumber(fields[key], out); };
    if (!read(L"processid", pid) || pid > MAXDWORD || !read(L"processstarted", started) || !read(L"ownerwindow", owner) || !read(L"iconid", id) ||
        id > MAXDWORD || !read(L"washidden", wasHidden) || wasHidden > 1 || (fields.count(L"toolbar") && !read(L"toolbar", toolbar)) ||
        (fields.count(L"callback") && (!read(L"callback", callback) || callback > MAXDWORD)) || (version == 3) != fields.count(L"guid"))
        return false;
    icon             = {{(DWORD)pid, started, TrayOwner(owner), (UINT)id}, bool(wasHidden), fields[L"path"], fields[L"class"], (UINT)callback};
    const auto& guid = fields[L"guid"];
    icon.usesGuid    = !guid.empty();
    return icon.runtime.Valid() &&
           (!icon.usesGuid || (SUCCEEDED(CLSIDFromString((L"{" + guid + L"}").c_str(), &icon.guid)) && !IsEqualGUID(icon.guid, GUID_NULL)));
}
static bool ParseRecovery(const std::wstring& text, std::vector<Hidden>& records) {
    bool                 ini     = text.front() == L'[' || text.front() == L';';
    int                  version = 0;
    PortableIni::Entries fields;
    bool                 inIcon = false;
    auto                 finish = [&] { return !inIcon || ReadIcon(fields, version, records.emplace_back()); };
    PortableIni::Reader  row{text};
    while (row.Next()) {
        if (row.Comment())
            continue;
        if (!ini) {
            if (!ReadLegacyIcon(row.line, records.emplace_back()))
                return false;
        } else if (row.header) {
            if (!finish())
                return false;
            inIcon = row.section.starts_with(L"[icon");
            fields.clear();
        } else if (!row.Field()) {
            return false;
        } else if (row.section == L"[recovery]") {
            if (row.key == L"version")
                version = row.value == L"3" ? 3 : row.value == L"2" ? 2 : 0;
        } else if (!inIcon || !fields.emplace(row.key, row.value).second) {
            return false;
        }
    }
    return !ini || (version && finish());
}
bool ReadRecoveryFile(const std::wstring& path, std::vector<Hidden>& records, std::wstring* original) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    auto text = ReadText(path);
    if (original)
        *original = text;
    auto start = text.find_first_not_of(L"\ufeff \t\r\n");
    if (start == text.npos)
        return false;
    text.erase(0, start);
    const auto initial = records.size();
    if (ParseRecovery(text, records))
        return true;
    records.resize(initial);
    return false;
}
bool TraySession::RecoveryResult(bool ok, const wchar_t* error) {
    recovery.healthy = ok;
    if (!ok)
        LogError(error);
    return ok;
}
bool TraySession::ImportRecovery(std::wstring* original) {
    // 两份文件都通过校验后才合并，避免将不完整的恢复记录写回磁盘。
    auto&               journal = recovery;
    std::vector<Hidden> records;
    if (!ReadRecoveryFile(journal.path, records, original) || (journal.HasLegacy() && !ReadRecoveryFile(journal.legacyPath, records)))
        return RecoveryResult(false, L"恢复记录无法完整读取，已保留文件并暂停新的隐藏操作");
    for (auto& entry : records)
        if (std::none_of(journal.records.begin(), journal.records.end(), [&](auto& r) { return r.runtime == entry.runtime; }))
            journal.records.push_back(std::move(entry));
    journal.healthy = true;
    return true;
}
bool TraySession::WriteRecovery(bool reuseUnchanged, const std::wstring* original) {
    auto& journal = recovery;
    auto  remove  = [](const std::wstring& path) { return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND; };
    if (journal.records.empty())
        return RecoveryResult(remove(journal.path) && (!journal.HasLegacy() || remove(journal.legacyPath)), L"恢复记录无法清理，文件已保留");
    std::wstring text = L"; TrayGroups recovery ownership journal. Do not delete while icons are "
                        L"hidden.\r\n[Recovery]\r\nVersion=3\r\n";
    for (size_t n = 0; n < journal.records.size(); n++) {
        const auto& h = journal.records[n];
        text += L"\r\n[Icon" + std::to_wstring(n + 1) + L"]\r\nPath=" + Escape(h.path) + L"\r\nClass=" + Escape(h.ownerClass) + L"\r\nProcessId=" +
                std::to_wstring(h.runtime.pid) + L"\r\nProcessStarted=" + std::to_wstring(h.runtime.started) + L"\r\nOwnerWindow=" +
                std::to_wstring((ULONG_PTR)h.runtime.owner) + L"\r\nIconId=" + std::to_wstring(h.runtime.id) + L"\r\nCallback=" +
                std::to_wstring(h.callback) + L"\r\nWasHidden=" + std::to_wstring(h.originalHidden) + L"\r\nGuid=" +
                (h.usesGuid ? GuidKey(h.guid) : L"") + L"\r\n";
    }
    // 例行刷新可复用已落盘的同一份记录。首次隐藏仍走完整的持久化流程。
    bool legacy = journal.HasLegacy() && GetFileAttributesW(journal.legacyPath.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (reuseUnchanged && !legacy && (original ? *original == text : ReadText(journal.path) == text))
        return true;
    return RecoveryResult(PortableIni::Save(journal.path, text) && (!legacy || remove(journal.legacyPath)), L"恢复记录落盘失败，已暂停新的隐藏操作");
}
bool TraySession::RecoveryStillHidden(const Hidden& record, const std::vector<TrayItem>& live) {
    bool found = false;
    for (const auto& item : live)
        if (RecoveryMatches(record, item)) {
            found = true;
            if (item.state & TBSTATE_HIDDEN)
                return true;
        }
    return !found && RuntimeAlive(record.runtime);
}
// 退出和取消分组共用同一批次。显隐操作会重排工具栏，必须从新的快照确认结果。
static void RequestRestore(const Hidden& record, const std::vector<TrayItem>& current) {
    for (const auto& item : current) {
        if (!(item.state & TBSTATE_HIDDEN) || !RecoveryMatches(record, item))
            continue;
        bool restored = RequestVisibility(item, false);
        DebugLog::Write(L"RESTORE requested owner=" + std::to_wstring((ULONG_PTR)item.owner) + L" id=" + std::to_wstring(item.id) + L" accepted=" +
                        std::to_wstring(restored));
        return;
    }
}
bool TraySession::RestoreHidden(RestoreScope scope) {
    std::wstring original;
    auto&        records = recovery.records;
    const bool   all     = scope == RestoreScope::All;
    if (!ImportRecovery(&original))
        return false;
    if (all && records.empty())
        return true;
    const auto                 initial = records.size();
    std::vector<Hidden>        keep;
    std::vector<const Hidden*> targets;
    for (const auto& record : records) {
        if (record.originalHidden)
            continue;
        // 例行刷新保留仍在分组内的图标，以及暂时查不到位置的存活图标。
        auto item = all ? icons.end() : std::ranges::find_if(icons, [&](const auto& icon) { return RecoveryMatches(record, icon); });
        if (all || (item != icons.end() && (item->group.empty() || item->pending)))
            targets.push_back(&record);
        else if (item != icons.end() || RuntimeAlive(record.runtime))
            keep.push_back(record);
    }
    if (!targets.empty()) {
        auto current = Explorer::ReadLocations(records);
        for (const auto* record : targets)
            RequestRestore(*record, current);
        current = Explorer::ReadLocations(records);
        for (const auto* record : targets) {
            if (RecoveryStillHidden(*record, current)) {
                keep.push_back(*record);
                continue;
            }
            for (auto& item : icons)
                if (RecoveryMatches(*record, item))
                    item.state &= ~TBSTATE_HIDDEN;
        }
    }
    records = std::move(keep);
    if (all)
        DebugLog::Write(L"RESTORE verified resolved=" + std::to_wstring(initial - records.size()) + L" pending=" + std::to_wstring(records.size()));
    return WriteRecovery(!all, &original);
}
bool TraySession::RetryRestore() {
    for (unsigned attempt = 0; attempt < 15; ++attempt) {
        RestoreHidden();
        if (!recovery.healthy || recovery.records.empty())
            return recovery.healthy && recovery.records.empty();
        Sleep(150);
    }
    return false;
}
void TraySession::MigrateLegacyRecovery() {
    // 分别合并两种旧记录，只有新记录完整落盘后才删除对应的旧文件。
    for (auto name : {L"\\restore-icons.ini", L"\\restore-icons.tsv"}) {
        recovery.legacyPath = root + name;
        if (recovery.legacyPath == recovery.path || GetFileAttributesW(recovery.legacyPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        if (!ImportRecovery() || !WriteRecovery())
            return;
    }
    recovery.legacyPath.clear();
}

static std::wstring GuardReadyName(DWORD pid, uint64_t started) {
    return L"Local\\Crli.TrayGroups.RecoveryReady." + std::to_wstring(pid) + L"." + std::to_wstring(started);
}
bool TraySession::EnsureRecoveryGuard() {
    // 第一次隐藏前握手，保证主进程被单独强制结束时仍有独立进程接手恢复。
#ifdef NATIVE_TEST_BUILD
    return true; // Production process supervision is exercised separately.
#else
    if (recovery.guard && WaitForSingleObject(recovery.guard, 0) == WAIT_TIMEOUT)
        return true;
    recovery.guard                  = nullptr;
    DWORD                 pid       = GetCurrentProcessId();
    uint64_t              started   = ProcessStart(GetCurrentProcess());
    std::wstring          readyName = GuardReadyName(pid, started);
    NativeHandles::Handle ready(CreateEventW(nullptr, TRUE, FALSE, readyName.c_str()));
    if (!ready)
        return false;
    auto args      = L"--recovery-watch " + std::to_wstring(pid) + L" " + std::to_wstring(started) + L" \"" + recovery.path + L"\"";
    recovery.guard = LaunchProcess(ExePath(), args, root, true);
    bool ok        = recovery.guard && WaitForSingleObject(ready, 3000) == WAIT_OBJECT_0 && WaitForSingleObject(recovery.guard, 0) == WAIT_TIMEOUT;
    DebugLog::Write(L"RECOVERY guard ready=" + std::to_wstring(ok));
    if (!ok)
        LogError(L"恢复看护未就绪，本次不会隐藏图标");
    return ok;
#endif
}
int TraySession::RunRecoveryWatch(const std::wstring& arguments) {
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
    recovery.path = quoted.substr(1, quoted.size() - 2);
    root          = recovery.path.substr(0, recovery.path.find_last_of(L'\\'));
    DebugLog::Initialize(root);
    DWORD pid = (DWORD)pidValue;
    DebugLog::Write(L"RECOVERY guard started owner=" + std::to_wstring(pid) + L" journal=" + recovery.path);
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
    DebugLog::Write(L"RECOVERY guard observed parent exit pid=" + std::to_wstring(pid));
    bool ok = RetryRestore();
    DebugLog::Write(L"RECOVERY guard finished pending=" + std::to_wstring(recovery.records.size()));
    return ok ? 0 : 1;
}
