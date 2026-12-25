#include "TrayGuid.h"
#include "../../src/common/TraySupport.h"
#include <algorithm>
#include <objbase.h>
#include <ranges>
#include <shlobj.h>

namespace TrayGuid {
// COM 对象由进程外实现，接口类型不能放匿名命名空间，否则 GCC 可能按本地类型去虚化。
namespace Detail {
// 这些是 Explorer 服务/接口的标识，不是任何托盘图标的 GUID。
constexpr GUID TrayNotifyClass  = {0x25dead04, 0x1eac, 0x4911, {0x9e, 0x3a, 0xad, 0x0a, 0x4a, 0xb5, 0x60, 0xfd}};
constexpr GUID NotifyCallbackId = {0xd782ccba, 0xafb0, 0x43f1, {0x94, 0xdb, 0xfd, 0xa3, 0x77, 0x9e, 0xac, 0xcb}};
constexpr GUID TrayNotify8Id    = {0xd133ce13, 0x3537, 0x48ba, {0x93, 0xa7, 0xaf, 0xcd, 0x5d, 0x20, 0x53, 0xb4}};
struct NotifyItem {
    PWSTR executable, tip;
    HICON image;
    HWND  owner;
    DWORD preference;
    UINT  id;
    GUID  guid;
};
static_assert(sizeof(NotifyItem) == 56, "Research probe expects x64 notification layout");
struct NotifyCallback : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Notify(ULONG event, const NotifyItem* item) = 0;
};
// 仅声明使用到的 vtable 前缀；不调用 SetPreference 等修改状态的方法。
struct TrayNotify : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE RegisterCallback(NotifyCallback* callback, ULONG* cookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnregisterCallback(ULONG cookie)                          = 0;
};
class Callback final : public NotifyCallback {
    LONG references = 1;

  public:
    std::vector<Record>       records;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != NotifyCallbackId)
            return E_NOINTERFACE;
        *out = static_cast<NotifyCallback*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (!left)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Notify(ULONG, const NotifyItem* item) override {
        if (!item)
            return E_POINTER;
        // 指针仅在回调期间有效，复制数据；HICON 借用且不释放。
        Record record{item->executable ? item->executable : L"", TrayOwner((ULONG_PTR)item->owner), item->id, item->guid, item->preference};
        record.pid = TraySupport::WindowPid(record.owner);
        if (record.pid)
            record.processStarted = TraySupport::ProcessStart(TraySupport::QueryProcess(record.pid));
        records.push_back(std::move(record));
        return S_OK;
    }
};
} // namespace Detail
using namespace Detail;
bool Snapshot::Ok() const {
    return SUCCEEDED(created) && SUCCEEDED(registered) && SUCCEEDED(unregistered);
}
Snapshot ReadSnapshot() {
    Snapshot snapshot;
    snapshot.created = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(snapshot.created))
        return snapshot;
    TrayNotify* service = nullptr;
    snapshot.created    = CoCreateInstance(TrayNotifyClass, nullptr, CLSCTX_LOCAL_SERVER, TrayNotify8Id, (void**)&service);
    if (SUCCEEDED(snapshot.created)) {
        ULONG     cookie    = 0;
        Callback* callback  = new Callback;
        snapshot.registered = service->RegisterCallback(callback, &cookie);
        if (SUCCEEDED(snapshot.registered))
            snapshot.unregistered = service->UnregisterCallback(cookie);
        snapshot.records = std::move(callback->records);
        callback->Release();
        service->Release();
    }
    CoUninitialize();
    return snapshot;
}
std::wstring NormalizeExecutable(const std::wstring& executable) {
    std::wstring path = executable;
    if (!path.empty() && path.front() == L'{') {
        size_t end = path.find(L'}');
        if (end == std::wstring::npos)
            return L"";
        GUID  folder   = {};
        PWSTR resolved = nullptr;
        if (FAILED(CLSIDFromString(path.substr(0, end + 1).c_str(), &folder)) || FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &resolved)))
            return L"";
        path = std::wstring(resolved) + path.substr(end + 1);
        CoTaskMemFree(resolved);
    }
    return TraySupport::Lower(path);
}
bool FindLiveAddress(const Snapshot& snapshot, HWND owner, UINT id, const std::wstring& executable, GUID& guid, bool& usesGuid) {
    guid     = {};
    usesGuid = false;
    owner    = TrayOwner((ULONG_PTR)owner);
    if (!snapshot.Ok() || !owner || !IsWindow(owner) || executable.empty())
        return false;
    using namespace TraySupport;
    auto pid = WindowPid(owner);
    // 先筛选地址。已折叠图标通常不在快照中，无候选时无需再打开进程。
    auto matches = snapshot.records | std::views::filter([&](const Record& r) { return r.owner == owner && r.id == id && r.pid == pid; });
    if (matches.empty())
        return false;
    auto process  = QueryProcess(pid);
    auto started  = ProcessStart(process);
    auto expected = Lower(executable);
    if (!started || Lower(ProcessPath(process)) != expected)
        return false;
    const GUID* candidate = nullptr;
    for (const auto& r : matches) {
        if (r.processStarted != started || NormalizeExecutable(r.executable) != expected)
            continue;
        if (candidate && *candidate != r.guid)
            return false;
        candidate = &r.guid;
    }
    if (!candidate || WindowPid(owner) != pid || ProcessStart(QueryProcess(pid)) != started)
        return false;
    guid     = *candidate;
    usesGuid = guid != GUID_NULL;
    return true;
}
} // namespace TrayGuid
