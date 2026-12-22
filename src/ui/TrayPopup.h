#pragma once
#include "../common/Win32.h"

#include "../tray/TrayPanel.h"
#include "TraySettingsIds.h"

namespace CaptureMenu {
inline constexpr UINT CaptureNowCommand = 2101, PauseCommand = 2102, SettingsCommand = 2103, ResourcesCommand = 2104, FolderCommand = 2105;
}
inline constexpr auto PopupClass  = L"Crli.TrayGroups.Popup";
inline constexpr UINT SingleTimer = 4, CaptureStatusControl = IDC_UI_SUBTITLE;
POINT                 PanelAnchor();
RECT                  PanelWorkArea(POINT point);
LRESULT CALLBACK      PopupProc(HWND, UINT, WPARAM, LPARAM);
using ImageListOwner = NativeHandles::Unique<HIMAGELIST, ImageList_Destroy>;
struct PanelWindow {
    HWND                                       window{}, list{};
    ImageListOwner                             images{};
    NativeHandles::Unique<HFONT, DeleteObject> font{};
    int                                        pending = -1;
    std::vector<TrayItem>                      icons;
    bool                                       folding{};
    void (*activate)(const TrayItem&, int, POINT){};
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
