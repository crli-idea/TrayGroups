#include "../common/Win32.h"

#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"
#include "TraySettingsIds.h"
#include "UiStyle.h"
#include "WallpaperPage.h"
#include <commdlg.h>

namespace WallpaperPage {
#ifdef NATIVE_TEST_BUILD
std::wstring (*testBrowse)(HWND, const std::wstring&) = nullptr;
#endif
namespace {
struct State {
    std::wstring                                 directory;
    Wallpaper::Draft&                            draft;
    std::wstring                                 previewPath;
    std::vector<HWND>                            markers;
    int                                          selected = -1;
    bool                                         filling  = false;
    NativeHandles::Unique<HBITMAP, DeleteObject> preview{};
};
State* Get(HWND page) {
    return (State*)GetWindowLongPtrW(page, DWLP_USER);
}
void Status(HWND page, const std::wstring& text) {
    SetDlgItemTextW(page, IDC_WALL_STATUS, text.c_str());
}
std::wstring DisplayName(const Wallpaper::Monitor& m, int number) {
    return std::to_wstring(number) + L" · " + Wallpaper::Label(m) + (m.connected ? L"" : L"（未连接）");
}
void Preview(HWND page, State& state, const std::wstring& path) {
    if (state.preview && path == state.previewPath)
        return;
    state.previewPath = path;
    auto previous     = (HBITMAP)SendDlgItemMessageW(page, IDC_WALL_PREVIEW, STM_SETIMAGE, IMAGE_BITMAP, 0);
    // Static 可能为含 alpha 的 DIB 创建副本，返回句柄也必须释放。
    if (previous && previous != state.preview)
        DeleteObject(previous);
    state.preview.Reset();
    if (path.empty())
        return;
    RECT box;
    GetClientRect(GetDlgItem(page, IDC_WALL_PREVIEW), &box);
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    state.preview       = Wallpaper::Thumbnail(path, {std::max(1L, box.right), std::max(1L, box.bottom)});
    if (SUCCEEDED(initialized))
        CoUninitialize();
    if (state.preview)
        SendDlgItemMessageW(page, IDC_WALL_PREVIEW, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)(HBITMAP)state.preview);
}
void Select(HWND page, State& state, int index) {
    state.filling  = true;
    state.selected = index;
    bool valid     = index >= 0 && index < (int)state.draft.rows.size();
    bool connected = valid && state.draft.rows[index].monitor.connected;
    for (int id : {IDC_WALL_IMAGE, IDC_WALL_BROWSE, IDC_WALL_DEFAULT})
        EnableWindow(GetDlgItem(page, id), connected);
    if (valid) {
        const auto&  row     = state.draft.rows[index];
        const auto&  m       = row.monitor;
        std::wstring details = L"分辨率　    " + std::to_wstring(m.rect.right - m.rect.left) + L" × " + std::to_wstring(m.rect.bottom - m.rect.top) +
                               L"\r\n桌面坐标    " + std::to_wstring(m.rect.left) + L", " + std::to_wstring(m.rect.top) + L"\r\n识别方式    " +
                               (m.portableIdentity ? L"硬件序列号，换接口仍可识别" : L"设备路径，换接口后需重新确认");
        SetDlgItemTextW(page, IDC_WALL_DETAILS, details.c_str());
        SetDlgItemTextW(page, IDC_WALL_IMAGE, row.Image().c_str());
        Preview(page, state, row.Image());
        Status(page, connected ? L"点击应用保存所选屏幕的壁纸。显示方式对所有屏幕生效。" : L"请先连接此显示器再设置壁纸。");
    } else {
        SetDlgItemTextW(page, IDC_WALL_DETAILS, L"未检测到显示器。");
        SetDlgItemTextW(page, IDC_WALL_IMAGE, L"");
        Preview(page, state, L"");
    }
    state.filling = false;
}
std::wstring Browse(HWND page, const std::wstring& current) {
#ifdef NATIVE_TEST_BUILD
    if (testBrowse)
        return testBrowse(page, current);
#endif
    wchar_t file[32768] = {};
    wcsncpy_s(file, current.c_str(), _TRUNCATE);
    OPENFILENAMEW open{sizeof(open)};
    open.hwndOwner   = GetParent(page);
    open.lpstrFile   = file;
    open.nMaxFile    = 32768;
    open.lpstrFilter = L"壁纸图片 (*.jpg;*.jpeg;*.png;*.bmp)\0*.jpg;*.jpeg;*.png;*.bmp\0所有文件\0*.*\0\0";
    open.lpstrTitle  = L"选择此显示器的壁纸";
    open.Flags       = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&open) ? file : L"";
}
LRESULT CALLBACK IdentifyProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_CREATE) {
        auto font = UiStyle::MessageFont(GetDpiForWindow(window), 18);
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)font);
        RECT client;
        GetClientRect(window, &client);
        auto text = (const wchar_t*)((CREATESTRUCTW*)l)->lpCreateParams;
        UiStyle::Child(window, L"STATIC", text, SS_CENTER, 12, 18, client.right - 24, client.bottom - 24, 0, font);
        SetTimer(window, 1, 3000, nullptr);
        return 0;
    }
    if (message == WM_TIMER) {
        DestroyWindow(window);
        return 0;
    }
    if (message == WM_NCDESTROY) {
        KillTimer(window, 1);
        DeleteObject((HFONT)GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    return DefWindowProcW(window, message, w, l);
}
void Identify(HWND page, State& state) {
    // GetMonitorRECT 使用物理坐标；标记创建也统一为每屏 DPI，避免混合缩放时落到错误屏幕。
    struct DpiScope {
        DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ~DpiScope() {
            if (previous)
                SetThreadDpiAwarenessContext(previous);
        }
    } dpi;
    const wchar_t* name = L"Crli.TrayGroups.MonitorIdentify";
    // 标记由设置窗口拥有。句柄可能被复用，销毁前验证所有者和窗口类别。
    for (HWND window : state.markers) {
        wchar_t cls[64]{};
        if (GetWindow(window, GW_OWNER) == GetParent(page) && GetClassNameW(window, cls, 64) && !wcscmp(cls, name))
            DestroyWindow(window);
    }
    state.markers.clear();
    UiStyle::Register(name, IdentifyProc, nullptr, 0, COLOR_BTNFACE);
    // 重新读取避免在已断开的屏幕坐标显示标记。
    Wallpaper::Snapshot live;
    std::wstring        error;
    if (!Wallpaper::Read(live, error)) {
        Status(page, error);
        return;
    }
    int number = 0;
    for (const auto& row : state.draft.rows) {
        ++number;
        auto current = std::find_if(live.monitors.begin(), live.monitors.end(), [&](const Wallpaper::Monitor& m) {
            return m.connected && m.devicePath == row.monitor.devicePath && m.identity == row.monitor.identity;
        });
        if (current == live.monitors.end())
            continue;
        std::wstring text  = DisplayName(*current, number) + L"\r\n" + std::to_wstring(current->rect.right - current->rect.left) + L" × " +
                             std::to_wstring(current->rect.bottom - current->rect.top);
        int          width = std::min(600L, current->rect.right - current->rect.left), height = 140;
        HWND overlay = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, name, L"识别显示器", WS_POPUP | WS_BORDER,
                                       current->rect.left + (current->rect.right - current->rect.left - width) / 2, current->rect.top + 40, width,
                                       height, GetParent(page), nullptr, GetModuleHandleW(nullptr), (void*)text.c_str());
        if (overlay) {
            state.markers.push_back(overlay);
            ShowWindow(overlay, SW_SHOWNOACTIVATE);
        }
    }
    Status(page, L"已在当前连接的屏幕上显示型号和序列号，3 秒后自动消失。");
}
} // namespace
void Refresh(HWND page) {
    auto state = Get(page);
    if (!state)
        return;
    Wallpaper::Snapshot snapshot;
    std::wstring        error;
    if (!Wallpaper::Read(snapshot, error)) {
        Status(page, error);
        return;
    }
    const auto&  rows = state->draft.rows;
    std::wstring selected;
    if ((size_t)state->selected < rows.size())
        selected = rows[state->selected].monitor.devicePath;
    bool kept      = state->draft.Refresh(std::move(snapshot.monitors));
    state->filling = true;
    HWND combo     = GetDlgItem(page, IDC_WALL_MONITOR);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    int index = rows.empty() ? -1 : 0;
    for (size_t n = 0; n < rows.size(); ++n) {
        auto label = DisplayName(rows[n].monitor, (int)n + 1);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)label.c_str());
        if (rows[n].monitor.devicePath == selected)
            index = (int)n;
    }
    if (!state->draft.position)
        SendDlgItemMessageW(page, IDC_WALL_POSITION, CB_SETCURSEL, (WPARAM)snapshot.position, 0);
    SendMessageW(combo, CB_SETCURSEL, index, 0);
    Select(page, *state, index);
    if (!kept)
        Status(page, L"部分显示器已断开，对应草稿已移除；请重新选择并确认。");
    else if (snapshot.slideshow)
        Status(page, L"Windows 正在轮换壁纸；应用静态图片会更改当前轮换状态。");
}
void Initialize(HWND page, const std::wstring& directory, Wallpaper::Draft& draft) {
    if (Get(page))
        return;
    auto state = new State{directory, draft};
    SetWindowLongPtrW(page, DWLP_USER, (LONG_PTR)state);
    const wchar_t* positions[] = {L"居中", L"平铺", L"拉伸", L"适应", L"填充", L"跨屏（所有显示器）"};
    for (auto text : positions)
        SendDlgItemMessageW(page, IDC_WALL_POSITION, CB_ADDSTRING, 0, (LPARAM)text);
    SendDlgItemMessageW(page, IDC_WALL_IMAGE, EM_SETLIMITTEXT, 32767, 0);
    Refresh(page);
}
void Destroy(HWND page) {
    auto state = Get(page);
    if (!state)
        return;
    Preview(page, *state, L"");
    SetWindowLongPtrW(page, DWLP_USER, 0);
    delete state;
}

INT_PTR Command(HWND page, WPARAM command, const Config::Node& options) {
    auto state = Get(page);
    if (!state || state->filling)
        return FALSE;
    switch (command) {
    case IDC_WALL_REFRESH:
        Refresh(page);
        return TRUE;
    case IDC_WALL_IDENTIFY:
        Identify(page, *state);
        return TRUE;
    case MAKEWPARAM(IDC_WALL_MONITOR, CBN_SELCHANGE):
        Select(page, *state, (int)SendDlgItemMessageW(page, IDC_WALL_MONITOR, CB_GETCURSEL, 0, 0));
        return TRUE;
    case MAKEWPARAM(IDC_WALL_POSITION, CBN_SELCHANGE):
        state->draft.position = (DESKTOP_WALLPAPER_POSITION)SendDlgItemMessageW(page, IDC_WALL_POSITION, CB_GETCURSEL, 0, 0);
        PropSheet_Changed(GetParent(page), page);
        return TRUE;
    }

    // 只有针对某台显示器的操作才需要有效的选中行。
    if ((size_t)state->selected >= state->draft.rows.size())
        return FALSE;
    auto& row = state->draft.rows[state->selected];
    if (!row.monitor.connected)
        return FALSE;
    switch (command) {
    case MAKEWPARAM(IDC_WALL_IMAGE, EN_KILLFOCUS):
        Preview(page, *state, row.Image());
        return TRUE;
    case MAKEWPARAM(IDC_WALL_IMAGE, EN_CHANGE):
        row.edit = TraySupport::WindowText(GetDlgItem(page, IDC_WALL_IMAGE));
        PropSheet_Changed(GetParent(page), page);
        Status(page, L"图片修改尚未应用；切换显示器会保留草稿，取消或 X 放弃。");
        return TRUE;
    case IDC_WALL_BROWSE:
    case IDC_WALL_DEFAULT: {
        const auto& rect       = row.monitor.rect;
        bool        useDefault = command == IDC_WALL_DEFAULT;
        auto        path       = useDefault ? Wallpaper::DefaultImage(state->directory, rect.right - rect.left, rect.bottom - rect.top, options)
                                            : Browse(page, row.Image());
        if (useDefault && (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)) {
            Status(page, L"该分辨率的默认图片未配置或不存在，请检查程序旁 groups.yml。");
            return TRUE;
        }
        if (path.empty())
            return TRUE;
        SetDlgItemTextW(page, IDC_WALL_IMAGE, path.c_str());
        Preview(page, *state, path);
        if (useDefault)
            Status(page, L"已按所选屏幕分辨率选中默认图片，点击应用后生效。");
        return TRUE;
    }
    default:
        return FALSE;
    }
}
} // namespace WallpaperPage
