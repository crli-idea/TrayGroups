#pragma once
#include "../session/TraySession.h"

// 只有分组插件接收可写的托盘会话。
struct GroupContext {
    TraySession& tray;
    HWND         window;
    int&         refoldAttempts;
    bool         editing;
};
struct GroupApi {
    bool (*forward)(GroupContext, const TrayItem&, int, POINT);
    void (*checkAfterClick)(GroupContext);
    void (*configure)(TraySession&, bool start);
};
