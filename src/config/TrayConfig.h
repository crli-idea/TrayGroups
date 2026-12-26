#pragma once
#include "../common/tg/Form.h"
#include "Node.h"
#include <optional>
#include <set>
#include <string>
#include <vector>
// 只管理 groups.yml 的可持久化设置；运行时绑定和恢复日志不属于配置。
namespace TrayConfig {
inline constexpr const wchar_t* MatchModes[] = {L"path-class-id", L"path-id", L"path-class-tip", L"path-guid"};
using tg::ui::Range;
// 系统图标视图尺寸采用 96 DPI 逻辑像素；字体和组标题遵循系统主题。
struct Panel {
    static constexpr Range    Width{340, 600}, IconSize{20, 44}, Columns{3, 6};
    int                       width = 420, iconSize = 28, columns = 4;
    bool                      showNames = true, showCapture = true;
    std::vector<std::wstring> groupOrder                     = {L"效率工具", L"影音娱乐", L"连接服务"};
    bool                      operator==(const Panel&) const = default;
};
inline constexpr tg::ui::Field<Panel> PanelFields[] = {
    {L"width", L"面板宽度", &Panel::width, Panel::Width, L"像素", 0, {tg::ui::Control::Slider, L"布局"}},
    {L"icon_size", L"图标大小", &Panel::iconSize, Panel::IconSize, L"像素", 0, {tg::ui::Control::Slider, L"布局"}},
    {L"columns", L"每行图标", &Panel::columns, Panel::Columns, L"个", 0, {tg::ui::Control::Auto, L"布局"}},
    {L"show_names", L"显示图标名称", &Panel::showNames, {}, L"", 0, {tg::ui::Control::Auto, L"显示内容"}},
    {L"show_capture", L"显示底部截图区", &Panel::showCapture, {}, L"", 0, {tg::ui::Control::Auto, L"显示内容", {}, L"capture"}},
};
struct WindowPosition {
    int left, top;
};
struct Settings {
    Panel                                panel;
    std::wstring                         iconMatch = L"path-guid";
    std::optional<WindowPosition>        position;
    bool                                 foldIcons = true, debugLogging = true;
    std::map<std::wstring, std::wstring> assignments, programAssignments, pathAssignments;
    void                                 Load(const std::wstring& path);
    void                                 Parse(const Config::Node& profile);
    void                                 Stage(Config::Node& groups) const;
    bool                                 Save(const std::wstring& path) const;
    std::set<std::wstring>               GroupNames() const;
    // 关闭设置窗口只合并位置，不能顺带保存用户尚未应用的分组编辑。
    bool SaveWindowPosition(const std::wstring& path, int left, int top);
};
// 恢复全部后暂停折叠，只修改开关并保留文件内其他设置及未知字段。
bool PauseFolding(const std::wstring& path);
bool RefineIconRule(const std::wstring& path, const std::wstring& oldKey, const std::wstring& newKey, const std::wstring& group);
} // namespace TrayConfig
