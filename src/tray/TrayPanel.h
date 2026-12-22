#pragma once
#include "TrayIdentity.h"
#include <commctrl.h>
#include <shellapi.h>
// 同一份托盘快照供命令行、设置和弹窗使用。测试只需提供 Explorer 的查询结果。
namespace TrayPanel {
std::vector<TrayItem> UniqueIcons(std::vector<TrayItem> locations, HWND exclude = nullptr);
struct Probe {
    bool overflowOpen;
    HRESULT (*lookup)(HWND owner, UINT id, const GUID& guid);
    bool (*commandMatches)(const TrayItem& icon);
};
void ResolveHints(std::vector<TrayItem>& icons, const TrayConfig::Settings& config, const std::vector<TrayItem>& previous, const Probe& probe);
void ApplyHint(TrayItem& copy, const TrayConfig::Settings& config);
enum class Status { Registered, Callback, Candidate, Pending, NoRule, NoCallback, Visible };
struct Decision {
    Status         status;
    std::wstring   group;
    const wchar_t* label;
    bool           Shown() const { return status == Status::Registered || status == Status::Callback || status == Status::Candidate; }
};
struct Group {
    std::wstring        name;
    std::vector<size_t> indices;
};
// 快照按原始索引保存图标及判断，分组只引用索引。界面与 CLI 共用同一份结果。
struct Model {
    std::vector<TrayItem> icons;
    std::vector<Decision> rows;
    std::vector<Group>    groups;
    size_t                count = 0;
};
Model                                  Build(std::vector<TrayItem> icons, const TrayConfig::Settings& config);
Decision                               Decide(const TrayItem& icon, const TrayConfig::Settings& config);
std::vector<size_t>                    DisplayOrder(const Model& model);
const wchar_t*                         Reason(Status status);
std::wstring                           ProcessName(const TrayItem& icon);
std::wstring                           FriendlyIconName(const TrayItem& icon);
bool                                   CanFold(const TrayItem& icon);
const TrayItem*                        ClickTarget(const TrayItem& selected, const std::vector<TrayItem>& current);
std::vector<std::pair<WPARAM, LPARAM>> CallbackSequence(UINT id, UINT version, int action, POINT pos);
} // namespace TrayPanel
