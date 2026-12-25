#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../explorer/Toolbar.h"
#include "../explorer/TrayAccess.h"
#include "TraySession.h"

using namespace TraySupport;
using namespace TrayIdentity;
using namespace Explorer;

void TraySession::CloseClickOverflow() {
    auto overflow = std::exchange(openedOverflow, nullptr);
    if (!overflow || overflow != FindWindowW(L"NotifyIconOverflowWindow", nullptr))
        return;
    // Esc 只收起，不会在 Explorer 正自行收起时反向打开。
    if (IsWindowVisible(overflow))
        PostMessageW(overflow, WM_KEYDOWN, VK_ESCAPE, 1);
}
void TraySession::LogError(const std::wstring& s) {
    lastError = s;
    DebugLog::Write(L"ERROR " + s);
    OutputDebugStringW((L"TrayGroups: " + s + L"\n").c_str());
}
std::vector<TrayItem> TraySession::ScanIcons(bool images, HWND exclude) const {
    return TrayPanel::UniqueIcons(Explorer::ReadLocations(recovery.records, images), exclude);
}
bool TraySession::OwnsHidden(const TrayItem& i) const {
    return std::any_of(recovery.records.begin(), recovery.records.end(), [&](const Hidden& h) { return !h.originalHidden && RecoveryMatches(h, i); });
}
