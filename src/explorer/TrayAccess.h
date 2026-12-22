#pragma once
#include "../tray/TrayPanel.h"
#include "TrayGuid.h"

// 调用方提供本次恢复记录。扫描不会修改分组、窗口或恢复文件。
namespace Explorer {
std::vector<TrayItem> ReadLocations(const std::vector<Hidden>& journal, bool images = false, const TrayItem* target = nullptr);
std::vector<TrayItem> ReadClickTarget(const TrayItem& identity, const std::vector<Hidden>& journal);
bool                  CurrentOwner(const TrayItem& item);
bool                  CommandMatches(const TrayItem& item);
TrayPanel::Probe      ExplorerProbe();
bool                  RequestVisibility(const TrayItem& item, bool hide);
#ifdef NATIVE_TEST_BUILD
inline bool            testingOwnIcons = false;
inline RuntimeIdentity testMissingRegistration;
std::vector<TrayItem>  ScanTestToolbar(HWND toolbar, bool images, const TrayItem* target = nullptr);
bool VerifyWindowAddress(const TrayItem& item, const TrayGuid::Snapshot& snapshot, const std::vector<Hidden>& journal, const TrayPanel::Probe& probe);
#endif
} // namespace Explorer
