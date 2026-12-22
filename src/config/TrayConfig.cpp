#include "TrayConfig.h"
#include "../common/TraySupport.h"
#include "PortableIni.h"
#include <algorithm>

namespace TrayConfig {
using namespace TraySupport;
std::set<std::wstring> Settings::GroupNames() const {
    std::set<std::wstring> groups;
    for (const auto* rules : {&assignments, &pathAssignments, &programAssignments})
        for (const auto& rule : *rules)
            if (!rule.second.empty())
                groups.insert(rule.second);
    return groups;
}
static bool ValidMatch(const std::wstring& value) {
    return std::find(std::begin(MatchModes), std::end(MatchModes), value) != std::end(MatchModes);
}

static void ReadPanel(Panel& panel, const PortableIni::SectionRows& fields) {
    auto number = [&](const wchar_t* key, int fallback, Range range) {
        auto value = fields.Get(key, Number(fallback));
        return std::clamp(_wtoi(value.c_str()), range.min, range.max);
    };
    panel.width       = number(L"width", panel.width, Panel::Width);
    panel.iconSize    = number(L"iconsize", panel.iconSize, Panel::IconSize);
    panel.columns     = number(L"columns", panel.columns, Panel::Columns);
    panel.showNames   = fields.Get(L"shownames", L"1") != L"0";
    panel.showCapture = fields.Get(L"showcapture", L"1") != L"0";
}

// 顺序以行在文件中的位置为准，编号可以重复。同名分组只保留第一次。
static void ReadOrder(Panel& panel, const PortableIni::SectionRows& order) {
    if (order.rows.empty())
        return;
    panel.groupOrder.clear();
    std::set<std::wstring> seen;
    for (const auto& [index, name] : order.rows)
        if (!name.empty() && seen.insert(name).second)
            panel.groupOrder.push_back(name);
}

void Settings::Load(const std::wstring& configPath) {
    Parse(ReadText(configPath));
}

void Settings::Parse(const std::wstring& text) {
    *this               = Settings{};
    auto        ini     = PortableIni::Sections(text);
    const auto& general = ini[L"[settings]"];
    foldIcons           = general.Get(L"foldoriginalicons", L"1") == L"1";
    debugLogging        = general.Get(L"debuglogging", L"1") == L"1";
    iconMatch           = general.Get(L"iconmatch", iconMatch, ValidMatch);

    ReadPanel(panel, ini[L"[panel]"]);
    ReadOrder(panel, ini[L"[grouporder]"]);
    programAssignments = ini[L"[programs]"].AsMap();
    pathAssignments    = ini[L"[paths]"].AsMap();
    assignments        = ini[L"[icons]"].AsMap(); // 空值表示主动取消分组。

    auto window          = ini[L"[window]"].AsMap();
    haveSettingsPosition = window.count(L"left") && window.count(L"top");
    settingsX            = _wtoi(window[L"left"].c_str());
    settingsY            = _wtoi(window[L"top"].c_str());
}
static std::wstring WindowSection(int settingsX, int settingsY) {
    return L"[Window]\nLeft=" + Number(settingsX) + L"\nTop=" + Number(settingsY) + L"\n";
}
// 后台细分规则时只替换目标键，保留手写注释、组名和其他设置。
bool RefineIconRule(const std::wstring& path, const std::wstring& oldKey, const std::wstring& newKey, const std::wstring& group) {
    PortableIni::Transaction change(path);
    size_t                   offset = std::wstring::npos, length = 0;
    bool                     conflict = false;
    PortableIni::Fields(change.text, [&](const auto& section, const auto& key, const auto& value, size_t start) {
        if (section != L"[icons]")
            return;
        if (key == newKey)
            conflict = true;
        if (key != oldKey)
            return;
        if (length || value != group)
            conflict = true;
        offset = start;
        length = key.size();
    });
    if (conflict || offset == std::wstring::npos)
        return false;
    change.text.replace(offset, length, newKey);
    return change.Save();
}
bool Settings::Save(const std::wstring& configPath) const {
    PortableIni::Transaction change(configPath);
    change.text = Merge(change.text);
    return change.Save();
}
std::wstring Settings::Merge(const std::wstring& original) const {
    auto text = L"; TrayGroups UTF-8. Right-click T -> Reload after manual edits.\n[Settings]\nFoldOriginalIcons=" + Number(foldIcons) +
                L"\nDebugLogging=" + Number(debugLogging) + L"\nIconMatch=" + iconMatch + L"\n";
    // 系统面板不读取旧版标签尺寸，保存时保留已有值。
    PortableIni::Lines(original, [&](const auto& section, const auto& line, bool, size_t, size_t) {
        if (section == L"[settings]" && Lower(Trim(line.substr(0, line.find(L'=')))) == L"defaultgrouplabelsize")
            text += line + L"\n";
    });
    text += PortableIni::Serialize(L"\n[Programs]", programAssignments);
    text += PortableIni::Serialize(L"\n[Paths]", pathAssignments);
    text += PortableIni::Serialize(L"\n[Icons]\n; Empty value means explicitly ungrouped.", assignments);
    text += L"\n[Panel]\nWidth=" + Number(panel.width) + L"\nIconSize=" + Number(panel.iconSize) + L"\nColumns=" + Number(panel.columns) +
            L"\nShowNames=" + Number(panel.showNames) + L"\nShowCapture=" + Number(panel.showCapture) + L"\n\n[GroupOrder]\n";
    for (size_t n = 0; n < panel.groupOrder.size(); ++n)
        text += Number(n + 1) + L"=" + Escape(panel.groupOrder[n]) + L"\n";
    if (haveSettingsPosition)
        text += L"\n" + WindowSection(settingsX, settingsY);
    auto extra = PortableIni::Without(original, {L"[settings]", L"[programs]", L"[paths]", L"[icons]", L"[panel]", L"[grouporder]", L"[window]"});
    if (!extra.empty())
        text += L"\n" + extra;
    return text;
}
bool Settings::SaveWindowPosition(const std::wstring& configPath, int left, int top) {
    std::wstring original;
    if (!PortableIni::Read(configPath, original))
        return false;
    auto saved = PortableIni::Section(original, L"[window]");
    if (saved[L"left"] != Number(left) || saved[L"top"] != Number(top)) {
        auto text = PortableIni::Replace(original, {L"[window]"}, WindowSection(left, top));
        if (!PortableIni::Save(configPath, text))
            return false;
    }
    settingsX            = left;
    settingsY            = top;
    haveSettingsPosition = true;
    return true;
}

bool PauseFolding(const std::wstring& configPath) {
    // 只替换开关，保留其他设置、换行和文件开头的 BOM。
    PortableIni::Transaction change(configPath);
    auto&                    text = change.text;
    size_t                   at = std::wstring::npos, length = 0;
    PortableIni::Lines(text, [&](const auto& section, const auto& line, bool header, size_t start, size_t count) {
        if (section != L"[settings]")
            return;
        if (header && !length)
            at = start + count;
        auto eq = line.find(L'=');
        if (eq != std::wstring::npos && Lower(Trim(line.substr(0, eq))) == L"foldoriginalicons") {
            at     = text.find(line, start);
            length = line.size();
        }
    });
    if (length)
        text.replace(at, length, L"FoldOriginalIcons=0");
    else if (at != std::wstring::npos)
        text.insert(at, L"\nFoldOriginalIcons=0\n");
    else
        text.insert(!text.empty() && text.front() == 0xfeff ? 1 : 0, L"[Settings]\nFoldOriginalIcons=0\n\n");
    return change.Save();
}
} // namespace TrayConfig
