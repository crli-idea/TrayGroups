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
            if (!rule.second.empty())
                groups.insert(rule.second);
    return groups;
}
bool ValidMatch(const std::wstring &value) {
    return value == L"path-guid" || value == L"path-class-id" || value == L"path-id" ||
           value == L"path-class-tip";
}
void Settings::Load(const std::wstring &configPath) {
    Parse(ReadText(configPath));
}
void Settings::Parse(const std::wstring &text) {
    *this = Settings{};
    bool ordered = false, hasX = false, hasY = false;
    PortableIni::Lines(text, [&](const auto &section, const auto &line, bool header, size_t,
                                 size_t) {
        if (header || line.empty() || line[0] == L';' || line[0] == L'#')
            return;
        auto pos = line.find(L'=');
        if (pos == std::wstring::npos)
            return;
        auto low = Lower(Trim(line.substr(0, pos))), val = Trim(line.substr(pos + 1));
        if (section == L"[settings]") {
            if (low == L"foldoriginalicons")
                foldIcons = val == L"1";
            else if (low == L"debuglogging")
                debugLogging = val == L"1";
            else if (low == L"iconmatch" && ValidMatch(val))
                iconMatch = val;
        } else if (section == L"[panel]") {
            int number = _wtoi(val.c_str());
            if (low == L"width")
                panel.width = std::clamp(number, 340, 600);
            else if (low == L"iconsize")
                panel.iconSize = std::clamp(number, 20, 44);
            else if (low == L"columns")
                panel.columns = std::clamp(number, 3, 6);
            else if (low == L"shownames")
                panel.showNames = val != L"0";
            else if (low == L"showcapture")
                panel.showCapture = val != L"0";
        } else if (section == L"[grouporder]") {
            if (!ordered) {
                panel.groupOrder.clear();
                ordered = true;
            }
            if (!val.empty() && std::find(panel.groupOrder.begin(), panel.groupOrder.end(), val) ==
                                    panel.groupOrder.end())
                panel.groupOrder.push_back(val);
        } else if (section == L"[programs]")
            programAssignments[low] = val;
        else if (section == L"[paths]")
            pathAssignments[low] = val;
        else if (section == L"[icons]")
            assignments[low] = val; // Empty means explicitly ungrouped.
        else if (section == L"[window]") {
            if (low == L"left") {
                settingsX = _wtoi(val.c_str());
                hasX = true;
            } else if (low == L"top") {
                settingsY = _wtoi(val.c_str());
                hasY = true;
            }
        }
    });
    haveSettingsPosition = hasX && hasY;
}
static std::wstring WindowSection(int settingsX, int settingsY) {
    return L"[Window]\nLeft=" + std::to_wstring(settingsX) + L"\nTop=" +
           std::to_wstring(settingsY) + L"\n";
}
// 后台细分规则时只替换目标键，保留手写注释、组名和其他设置。
bool RefineIconRule(const std::wstring &path, const std::wstring &oldKey,
                    const std::wstring &newKey, const std::wstring &group) {
    PortableIni::Transaction change(path);
    size_t offset = std::wstring::npos, length = 0;
    bool conflict = false;
    PortableIni::Lines(change.text,
                       [&](const auto &section, const auto &line, bool header, size_t at, size_t) {
                           if (header || section != L"[icons]")
                               return;
                           auto eq = line.find(L'=');
                           if (eq == std::wstring::npos)
                               return;
                           auto key = Trim(line.substr(0, eq));
                           auto normalized = Lower(key);
                           if (normalized == newKey)
                               conflict = true;
                           if (normalized == oldKey) {
                               if (length || Trim(line.substr(eq + 1)) != group)
                                   conflict = true;
                               offset = change.text.find(key, at);
                               length = key.size();
                           }
                       });
    if (conflict || offset == std::wstring::npos)
        return false;
    change.text.replace(offset, length, newKey);
    std::wstring error;
    return change.Save(error);
}
bool Settings::Save(const std::wstring &configPath) const {
    PortableIni::Transaction change(configPath);
    change.text = Merge(change.text);
    std::wstring error;
    return change.Save(error);
}
std::wstring Settings::Merge(const std::wstring &original) const {
    std::wstring text =
        L"; TrayGroups UTF-8. Right-click T -> Reload configuration after manual "
        L"edits.\n[Settings]\nFoldOriginalIcons=" +
        std::wstring(foldIcons ? L"1" : L"0") +
        L"\n"
        L"DebugLogging=" +
        std::wstring(debugLogging ? L"1" : L"0") +
        L"\n; Per-icon identity modes: path-guid (default), path-class-id, path-id, "
        L"path-class-tip.\nIconMatch=" +
        iconMatch + L"\n";
    // 系统面板不读取旧版标签尺寸，保存时保留已有值。
    PortableIni::Lines(original, [&](const auto &section, const auto &line, bool, size_t, size_t) {
        if (section == L"[settings]" &&
            Lower(Trim(line.substr(0, line.find(L'=')))) == L"defaultgrouplabelsize")
            text += line + L"\n";
    });
    text += L"\n[Programs]\n; Executable filename: all matching icons (explicit broad rules).\n";
    for (const auto &i : programAssignments)
        text += Escape(i.first) + L"=" + Escape(i.second) + L"\n";
    text += L"\n[Paths]\n; Full executable path: all icons belonging to this exact path.\n";
    for (const auto &i : pathAssignments)
        text += Escape(i.first) + L"=" + Escape(i.second) + L"\n";
    text += L"\n[Icons]\n; Per-icon overrides. Empty value means explicitly ungrouped.\n";
    for (const auto &i : assignments)
        text += Escape(i.first) + L"=" + Escape(i.second) + L"\n";
    text += L"\n[Panel]\n; Native system icon view, dimensions in logical pixels.\nWidth=" +
            std::to_wstring(panel.width) + L"\nIconSize=" + std::to_wstring(panel.iconSize) +
            L"\nColumns=" + std::to_wstring(panel.columns) + L"\nShowNames=" +
            std::to_wstring(panel.showNames) + L"\nShowCapture=" +
            std::to_wstring(panel.showCapture) +
            L"\n\n[GroupOrder]\n; Only existing groups are displayed, in file order.\n";
    for (size_t n = 0; n < panel.groupOrder.size(); ++n)
        text += std::to_wstring(n + 1) + L"=" + Escape(panel.groupOrder[n]) + L"\n";
    if (haveSettingsPosition)
        text += L"\n" + WindowSection(settingsX, settingsY);
    auto extra =
        PortableIni::Without(original, {L"[settings]", L"[programs]", L"[paths]", L"[icons]",
                                        L"[panel]", L"[grouporder]", L"[window]"});
    if (!extra.empty())
        text += L"\n" + extra;
    return text;
}
bool Settings::SaveWindowPosition(const std::wstring &configPath, int left, int top) {
    std::wstring original;
    if (!PortableIni::Read(configPath, original))
        return false;
    auto saved = PortableIni::Section(original, L"[window]");
    if (saved[L"left"] != std::to_wstring(left) || saved[L"top"] != std::to_wstring(top)) {
        auto text = PortableIni::Replace(original, {L"[window]"}, WindowSection(left, top));
        if (!PortableIni::Save(configPath, text))
            return false;
    }
    settingsX = left;
    settingsY = top;
    haveSettingsPosition = true;
    return true;
}

bool PauseFolding(const std::wstring &configPath) {
    // 只替换开关，保留其他设置、换行和文件开头的 BOM。
    PortableIni::Transaction change(configPath);
    auto &text = change.text;
    size_t at = std::wstring::npos, length = 0;
    PortableIni::Lines(text, [&](const auto &section, const auto &line, bool header, size_t start,
                                 size_t count) {
        if (section != L"[settings]")
            return;
        if (header && !length)
            at = start + count;
        auto eq = line.find(L'=');
        if (eq != std::wstring::npos && Lower(Trim(line.substr(0, eq))) == L"foldoriginalicons") {
            at = text.find(line, start);
            length = line.size();
        }
    });
    if (length)
        text.replace(at, length, L"FoldOriginalIcons=0");
    else if (at != std::wstring::npos)
        text.insert(at, L"\nFoldOriginalIcons=0\n");
    else
        text.insert(!text.empty() && text.front() == 0xfeff ? 1 : 0,
                    L"[Settings]\nFoldOriginalIcons=0\n\n");
    std::wstring error;
    return change.Save(error);
}

} // namespace TrayConfig
