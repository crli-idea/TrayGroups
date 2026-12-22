#include "PortableIni.h"
#include "TrayConfig.h"
#include "../common/TraySupport.h"
#include <algorithm>

namespace TrayConfig {
using namespace TraySupport;
std::set<std::wstring> Settings::GroupNames() const {
    std::set<std::wstring> groups;
    for (const auto *rules : {&assignments, &pathAssignments, &programAssignments})
        for (const auto &rule : *rules)
            if (!rule.second.empty()) groups.insert(rule.second);
    return groups;
}
bool ValidMatch(const std::wstring &value) {
    return value == L"path-guid" || value == L"path-class-id" || value == L"path-id" || value == L"path-class-tip";
}
void Settings::Load(const std::wstring &configPath) { Parse(ReadText(configPath)); }
void Settings::Parse(const std::wstring &text) {
    *this = Settings{};
    bool ordered = false, hasX = false, hasY = false;
    PortableIni::Fields(text, [&](const auto &section, const auto &low, const auto &val, size_t) {
        if (section == L"[settings]") {
            if (low == L"foldoriginalicons") foldIcons = val == L"1";
            else if (low == L"debuglogging") debugLogging = val == L"1";
            else if (low == L"iconmatch" && ValidMatch(val)) iconMatch = val;
        } else if (section == L"[panel]") {
            int number = _wtoi(val.c_str());
            if (low == L"width") panel.width = std::clamp(number, 340, 600);
            else if (low == L"iconsize") panel.iconSize = std::clamp(number, 20, 44);
            else if (low == L"columns") panel.columns = std::clamp(number, 3, 6);
            else if (low == L"shownames") panel.showNames = val != L"0";
            else if (low == L"showcapture") panel.showCapture = val != L"0";
        } else if (section == L"[grouporder]") {
            if (!ordered) { panel.groupOrder.clear(); ordered = true; }
            if (!val.empty() && std::find(panel.groupOrder.begin(), panel.groupOrder.end(), val) == panel.groupOrder.end())
                panel.groupOrder.push_back(val);
        } else if (section == L"[programs]") programAssignments[low] = val;
        else if (section == L"[paths]") pathAssignments[low] = val;
        else if (section == L"[icons]") assignments[low] = val; // Empty means explicitly ungrouped.
        else if (section == L"[window]") {
            if (low == L"left") {
                settingsX = _wtoi(val.c_str()); hasX = true;
            } else if (low == L"top") {
                settingsY = _wtoi(val.c_str()); hasY = true;
            }
        }
    });
    haveSettingsPosition = hasX && hasY;
}
static std::wstring WindowSection(int settingsX, int settingsY) {
    return L"[Window]\nLeft=" + Number(settingsX) + L"\nTop=" + Number(settingsY) + L"\n";
}
// 后台细分规则时只替换目标键，保留手写注释、组名和其他设置。
bool RefineIconRule(const std::wstring &path, const std::wstring &oldKey, const std::wstring &newKey, const std::wstring &group) {
    PortableIni::Transaction change(path);
    size_t offset = std::wstring::npos, length = 0; bool conflict = false;
    PortableIni::Fields(change.text, [&](const auto &section, const auto &key, const auto &value, size_t start) {
        if (section != L"[icons]") return;
        if (key == newKey) conflict = true;
        if (key != oldKey) return;
        if (length || value != group) conflict = true;
        offset = start; length = key.size();
    });
    if (conflict || offset == std::wstring::npos) return false;
    change.text.replace(offset, length, newKey);
    return change.Save();
}
bool Settings::Save(const std::wstring &configPath) const {
    PortableIni::Transaction change(configPath);
    change.text = Merge(change.text);
    return change.Save();
}
std::wstring Settings::Merge(const std::wstring &original) const {
    auto text = L"; TrayGroups UTF-8. Right-click T -> Reload after manual edits.\n[Settings]\nFoldOriginalIcons=" + Number(foldIcons) +
                L"\nDebugLogging=" + Number(debugLogging) + L"\nIconMatch=" + iconMatch + L"\n";
    // 系统面板不读取旧版标签尺寸，保存时保留已有值。
    PortableIni::Lines(original, [&](const auto &section, const auto &line, bool, size_t, size_t) {
        if (section == L"[settings]" && Lower(Trim(line.substr(0, line.find(L'=')))) == L"defaultgrouplabelsize") text += line + L"\n";
    });
    text += PortableIni::Serialize(L"\n[Programs]", programAssignments);
    text += PortableIni::Serialize(L"\n[Paths]", pathAssignments);
    text += PortableIni::Serialize(L"\n[Icons]\n; Empty value means explicitly ungrouped.", assignments);
    text += L"\n[Panel]\nWidth=" + Number(panel.width) + L"\nIconSize=" + Number(panel.iconSize) + L"\nColumns=" + Number(panel.columns) +
            L"\nShowNames=" + Number(panel.showNames) + L"\nShowCapture=" + Number(panel.showCapture) + L"\n\n[GroupOrder]\n";
    for (size_t n = 0; n < panel.groupOrder.size(); ++n) text += Number(n + 1) + L"=" + Escape(panel.groupOrder[n]) + L"\n";
    if (haveSettingsPosition) text += L"\n" + WindowSection(settingsX, settingsY);
    auto extra = PortableIni::Without(original, {L"[settings]", L"[programs]", L"[paths]", L"[icons]", L"[panel]", L"[grouporder]", L"[window]"});
    if (!extra.empty()) text += L"\n" + extra;
    return text;
}
bool Settings::SaveWindowPosition(const std::wstring &configPath, int left, int top) {
    std::wstring original; if (!PortableIni::Read(configPath, original)) return false;
    auto saved = PortableIni::Section(original, L"[window]");
    if (saved[L"left"] != Number(left) || saved[L"top"] != Number(top)) {
        auto text = PortableIni::Replace(original, {L"[window]"}, WindowSection(left, top));
        if (!PortableIni::Save(configPath, text)) return false;
    }
    settingsX = left; settingsY = top;
    haveSettingsPosition = true;
    return true;
}

bool PauseFolding(const std::wstring &configPath) {
    // 只替换开关，保留其他设置、换行和文件开头的 BOM。
    PortableIni::Transaction change(configPath);
    auto &text = change.text; size_t at = std::wstring::npos, length = 0;
    PortableIni::Lines(text, [&](const auto &section, const auto &line, bool header, size_t start, size_t count) {
        if (section != L"[settings]") return;
        if (header && !length) at = start + count;
        auto eq = line.find(L'=');
        if (eq != std::wstring::npos && Lower(Trim(line.substr(0, eq))) == L"foldoriginalicons") {
            at = text.find(line, start); length = line.size();
        }
    });
    if (length) text.replace(at, length, L"FoldOriginalIcons=0");
    else if (at != std::wstring::npos) text.insert(at, L"\nFoldOriginalIcons=0\n");
    else text.insert(!text.empty() && text.front() == 0xfeff ? 1 : 0, L"[Settings]\nFoldOriginalIcons=0\n\n");
    return change.Save();
}
} // namespace TrayConfig
