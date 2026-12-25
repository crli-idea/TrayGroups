#pragma once
#include "../session/TraySession.h"

// 只有分组插件接收可写的托盘会话。
struct GroupContext {
    TraySession& tray;
    HWND         window;
    int&         refoldAttempts;
    bool         editing;
    void (*refresh)(TraySession&);
};
struct GroupApi {
    bool (*forward)(GroupContext, const TrayItem&, int, POINT);
    void (*checkAfterClick)(GroupContext);
};
