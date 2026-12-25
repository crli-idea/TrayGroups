#pragma once
#include "../../src/common/Win32.h"

#include "../../src/ui/TraySettingsIds.h"
#include "TrayPanel.h"

#include <functional>

inline constexpr auto PopupClass  = L"Crli.TrayGroups.Popup";
inline constexpr UINT SingleTimer = 4, CaptureStatusControl = IDC_UI_SUBTITLE;
inline POINT          PanelAnchor() {
    POINT point{};
    GetCursorPos(&point);
    return point;
}
RECT             PanelWorkArea(POINT point);
LRESULT CALLBACK PopupProc(HWND, UINT, WPARAM, LPARAM);
using ImageListOwner = NativeHandles::Unique<HIMAGELIST, ImageList_Destroy>;
struct PanelWindow {
    HWND                                             window{}, list{};
    ImageListOwner                                   images{};
    NativeHandles::Unique<HFONT, DeleteObject>       font{};
    int                                              pending = -1;
    std::vector<TrayItem>                            icons;
    bool                                             folding{};
    std::function<void(const TrayItem&, int, POINT)> activate;
    std::vector<std::pair<UINT, const wchar_t*>>     buttons;
    std::wstring (*status)(bool){};
    void Open(HWND owner, POINT position, const TrayConfig::Panel& options, TrayPanel::Model data);
    void Close() {
        if (window)
            DestroyWindow(window);
    }
    RECT         TileRect(int index) const;
    std::wstring Caption(const TrayItem& item, int cellWidth, bool unique) const;
    void         PerformTile(int tile, int action, bool keyboard = false);
    int          CancelClick() {
        KillTimer(window, SingleTimer);
        return std::exchange(pending, -1);
    }
};
