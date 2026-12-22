// 主程序私有的 Explorer 托盘扫描实现，不独立保存应用状态。
// 进程/窗口缓存只在单次扫描中使用，避免长期缓存误命中复用的 PID 或 HWND。
#pragma once
struct TrayProcessInfo {
    std::wstring path;
    uint64_t     started = 0;
};
struct TrayScanContext {
    std::vector<TrayItem>&           items;
    bool                             includeImages;
    std::map<DWORD, TrayProcessInfo> processes;
    std::map<HWND, std::wstring>     classes;
    const TrayItem*                  target = nullptr;
    TrayItem                         DescribeButton(HWND toolbar, const TBBUTTON& button, const RemoteTrayData& data, DWORD ownerPid) {
        auto [process, fresh] = processes.try_emplace(ownerPid);
        if (fresh) {
            auto handle     = QueryProcess(ownerPid);
            process->second = {ProcessPath(handle), ProcessStart(handle)};
        }
        const auto& owner = process->second;
        TrayItem    item{toolbar, data.Owner(), data.id, data.callback, data.version, button.idCommand, button.fsState};
        item.path         = owner.path;
        size_t slash      = item.path.find_last_of(L"\\/");
        item.process      = item.path.empty() ? L"PID " + Number(ownerPid) : item.path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        auto [cls, first] = classes.try_emplace(item.owner);
        if (first)
            cls->second = OwnerClass(item.owner, ownerPid);
        item.ownerClass = cls->second;
        item.runtime    = {ownerPid, owner.started, item.owner, item.id};
        return item;
    }
};
// 全量扫描与单次点击共用相同的读取和校验。一个工具栏复用一页缓冲。
class ToolbarReader {
    HWND                        toolbar;
    NativeHandles::Handle       process;
    NativeHandles::RemoteBuffer buffer;

  public:
    explicit ToolbarReader(HWND bar)
        : toolbar(bar), process(OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ, FALSE, WindowPid(bar))), buffer(process, 4096) {}
    bool ReadAt(DWORD_PTR index, TBBUTTON& button, RemoteTrayData& data) const {
        DWORD_PTR ok     = 0;
        auto      memory = (ULONG_PTR)buffer.Get();
        return memory && Send(toolbar, TB_GETBUTTON, index, memory, ok) && ok && ReadMemory(process, memory, button) && button.dwData &&
               ReadMemory(process, button.dwData, data);
    }
    bool Read(const TrayItem& item, TBBUTTON& button, RemoteTrayData& data) const {
        DWORD_PTR index = 0;
        return toolbar == item.toolbar && Send(toolbar, TB_COMMANDTOINDEX, item.command, 0, index) && index != (DWORD_PTR)-1 &&
               ReadAt(index, button, data) && button.idCommand == item.command && data.Owner() == item.owner && data.id == item.id &&
               data.callback == item.callback;
    }
    bool LoadImage(TrayItem& item) const {
        TBBUTTON       button{};
        RemoteTrayData data{};
        if (!Read(item, button, data) || !data.icon || !item.runtime.pid || WindowPid(item.owner) != item.runtime.pid)
            return false;
        item.image = CopyIcon((HICON)data.icon);
        return item.image != nullptr;
    }
    std::wstring Tip(int command) const {
        DWORD_PTR chars = 0;
        SIZE_T    bytes = 0;
        if (!buffer.Get() || !Send(toolbar, TB_GETBUTTONTEXTW, command, (LPARAM)buffer.Get(), chars) || !chars || chars >= 1500)
            return {};
        std::wstring text(chars, 0);
        return ReadProcessMemory(process, buffer.Get(), text.data(), chars * sizeof(wchar_t), &bytes) ? text : L"";
    }
};
static void ReadToolbar(HWND toolbar, TrayScanContext& scan) {
    DWORD_PTR count = 0;
    if (!Send(toolbar, TB_BUTTONCOUNT, 0, 0, count) || !count || count >= 512)
        return;
    ToolbarReader reader(toolbar);
    for (DWORD_PTR index = 0; index < count; ++index) {
        TBBUTTON       button{};
        RemoteTrayData data{};
        if (!reader.ReadAt(index, button, data) || !IsWindow(data.Owner()))
            continue;
        if (scan.target && (scan.target->owner != data.Owner() || scan.target->id != data.id))
            continue;
        auto pid = WindowPid(data.Owner());
        if (!testingOwnIcons && pid == GetCurrentProcessId())
            continue;
        auto item = scan.DescribeButton(toolbar, button, data, pid);
        if (!scan.target)
            item.tip = reader.Tip(item.command);
        if (scan.includeImages && data.icon)
            item.image = CopyIcon((HICON)data.icon);
        scan.items.push_back(std::move(item));
    }
}
static bool CurrentOwner(const TrayItem& item) {
    auto pid = WindowPid(item.owner);
    return pid && pid == item.runtime.pid && item.owner == item.runtime.owner && item.id == item.runtime.id &&
           ProcessStart(QueryProcess(pid)) == item.runtime.started;
}
static BOOL CALLBACK ReadChild(HWND h, LPARAM p) {
    if (ClassOf(h) == L"ToolbarWindow32")
        ReadToolbar(h, *(TrayScanContext*)p);
    return TRUE;
}
static BOOL CALLBACK ReadRoot(HWND h, LPARAM p) {
    auto c = ClassOf(h);
    if (c == L"Shell_TrayWnd" || c == L"NotifyIconOverflowWindow" || c == L"Shell_SecondaryTrayWnd")
        EnumChildWindows(h, ReadChild, p);
    return TRUE;
}
static std::vector<TrayItem> ReadTrayLocations(bool includeImages = false, const TrayItem* target = nullptr) {
    // 恢复核验需要保留同一图标的所有工具栏位置。
    std::vector<TrayItem> result;
    TrayScanContext       scan{result, includeImages, {}, {}, target};
    EnumWindows(ReadRoot, (LPARAM)&scan);
    ResolveTrayGuids(result);
    return result;
}
static std::vector<TrayItem> ScanIcons(bool images, HWND exclude = nullptr) {
    return TrayPanel::UniqueIcons(ReadTrayLocations(images), exclude);
}
static std::vector<TrayItem> ReadTray(bool includeImages = true, HWND exclude = nullptr) {
    auto result = ScanIcons(includeImages, exclude);
    app.rules.ResolveGroups(result);
    return result;
}
