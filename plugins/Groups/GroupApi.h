#pragma once
#include "TraySession.h"

// 只有分组插件接收可写的托盘会话。
struct GroupContext {
    TraySession& tray;
    HWND         window;
    int&         refoldAttempts;
    bool         editing;
};
// 仅在调用期间借用当前设置页草稿，插件不持有窗口或宿主指针。
struct GroupEditor {
    const TraySession&                session;
    TrayIdentity::Grouping&           draft;
    std::vector<TrayItem>&            icons;
    std::vector<TrayPanel::Decision>& rows;
};
struct PanelWindow;
struct GroupApi {
    void (*refresh)(TraySession&, bool);
    void (*open)(TraySession&, PanelWindow&, HWND, POINT);
    void (*cancel)(TraySession&);
    bool (*restore)(TraySession&, bool retry);
    int (*command)(TraySession&, const std::wstring&, HWND);
    HIMAGELIST (*populate)(GroupEditor, HWND, std::vector<TrayItem>*);
    TrayIdentity::EditResult (*assign)(GroupEditor, TrayIdentity::Scope, const std::wstring&, const std::vector<int>&);
    void (*details)(GroupEditor, HWND, int);
    bool (*manage)(GroupEditor, HWND);
    void (*tip)(LPARAM, const std::vector<TrayItem>&, bool);

    bool (*forward)(GroupContext, const TrayItem&, int, POINT);
    void (*checkAfterClick)(GroupContext);
};
