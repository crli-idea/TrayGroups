#pragma once
#include "../common/TraySupport.h"
#include "../tray/TrayTypes.h"
#include <commctrl.h>

namespace Explorer {
std::wstring                   ClassOf(HWND window);
bool                           Send(HWND window, UINT message, WPARAM w, LPARAM l, DWORD_PTR& result);
template <class T> inline bool ReadMemory(HANDLE p, ULONG_PTR a, T& v) {
    SIZE_T n = 0;
    return ReadProcessMemory(p, (void*)a, &v, sizeof(v), &n) && n == sizeof(v);
}
struct RemoteTrayData {
    uint64_t owner;
    uint32_t id, callback, reserved, version;
    uint64_t icon;
    HWND     Owner() const { return TrayOwner(owner); }
};
static_assert(sizeof(RemoteTrayData) == 32, "Unexpected Explorer tray layout");
// 全量扫描与单次点击共用相同的读取和校验。一个工具栏复用一页缓冲。
class ToolbarReader {
    HWND                        toolbar;
    NativeHandles::Handle       process;
    NativeHandles::RemoteBuffer buffer;

  public:
    explicit ToolbarReader(HWND bar)
        : toolbar(bar), process(OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ, FALSE, TraySupport::WindowPid(bar))), buffer(process, 4096) {}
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
        if (!Read(item, button, data) || !data.icon || !item.runtime.pid || TraySupport::WindowPid(item.owner) != item.runtime.pid)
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
} // namespace Explorer
