#pragma once
#include "../common/Win32.h"

#include "../ui/TraySettingsIds.h"
#include "SettingsDraft.h"

// 每个窗口只借用所属会话。关闭时释放控件、图像和未提交的草稿。
struct SettingsWindow {
    TraySession*                                         session{};
    SettingsDraft                                        edit;
    HWND                                                 host{}, window{}, pages[SettingsPageCount]{}, list{}, group{}, fold{}, scope{}, match{};
    bool                                                 editing = false, filling = false;
    NativeHandles::Unique<HIMAGELIST, ImageList_Destroy> images{};
    NativeHandles::GdiObject                             heading{};
    void                                                 Show(TraySession& tray, HWND owner, HICON icon, int page, const PluginSet& plugins);
    void                                                 Reload(bool restoreOnly = false);
    void                                                 ReloadForm(int page, const Config::Node& plugin);
    bool                                                 HasChanges() const { return window && IsWindowEnabled(GetDlgItem(window, IDC_APPLY)); }
    void                                                 Fill(std::optional<std::vector<TrayItem>> scan = {});
    void                                                 Select(int page) { PropSheet_SetCurSel(window, nullptr, tabs[page]); }
    bool                                                 Process(MSG& message);
    bool                                                 ApplyGroupEdit(bool ungroup = false);
    RECT                                                 Placement() const;
    void                                                 RememberPosition() const;

  private:
    int                     tabs[SettingsPageCount]{};
    int                     firstPage{};
    std::wstring            summary;
    bool                    Create(TraySession& tray, HWND owner, HICON icon, int page);
    void                    CloseIfFinished();
    INT_PTR                 Command(HWND page, WPARAM w);
    void                    ShowAssignments();
    bool                    ReadForms();
    bool                    Apply(bool closing);
    static INT_PTR CALLBACK PageProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK SheetProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};
