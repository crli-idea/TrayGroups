// 只链接配置和身份模块；不包含主程序，也不枚举/修改真实托盘图标。
#include "../src/common/TraySupport.h"
#include "../src/config/TrayConfig.h"
#include "../src/tray/TrayDiagnostics.h"
#include "../src/tray/TrayIdentity.h"
#include <commctrl.h>
#include <iostream>

#include "TestFiles.h"

static bool passed = true;
static void Check(bool value, const char* message) {
    std::cout << (value ? "PASS " : "FAIL ") << message << '\n';
    passed &= value;
}

int main() {
    using namespace TraySupport;
    std::wstring folder = ExePath();
    folder.resize(folder.find_last_of(L'\\'));
    folder += L"\\core-modules";
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return 2;
    std::wstring path = folder + L"\\settings.ini";
    // 同一套临时文件用于配置、截图和更新。模拟写了一半才失败的编码器。
    std::wstring partial;
    Check(WriteText(path, L"original"), "create the original file for the failed-write fixture");
    {
        PendingFile pending;
        bool        wrote    = false;
        bool        complete = pending.Create(path, [&](HANDLE file) {
            wrote = WriteAll(file, "partial", 7);
            return false;
        });
        partial              = pending.Path();
        Check(wrote && !complete && !pending.Commit(path) && ReadText(path) == L"original",
              "an interrupted write cannot replace the original even if the caller tries to commit");
    }
    Check(!partial.empty() && GetFileAttributesW(partial.c_str()) == INVALID_FILE_ATTRIBUTES && ReadText(path) == L"original",
          "abandoning a partial write removes only the temporary file");

    TrayConfig::Settings parsed;
    parsed.Parse(L"\ufeff[SETTINGS]\r\nIconMatch=path-id\r\nIconMatch=unknown\r\nDebugLogging=0\r\n"
                 L"[GroupOrder]\n8=影音\n3=工具\n8=其他\n1=影音\n[Panel]\nWidth=480\n[panel]\nwidth=510\n"
                 L"[Icons]\nX=工具\nx=\n[Window]\nLeft=-1920\nTop=-80\n");
    Check(parsed.iconMatch == L"path-id" && !parsed.debugLogging && parsed.panel.width == 510,
          "repeated scalar fields take the last valid value across case-insensitive sections");
    Check(parsed.panel.groupOrder == std::vector<std::wstring>{L"影音", L"工具", L"其他"} && parsed.assignments.count(L"x") &&
              parsed.assignments.at(L"x").empty(),
          "group order follows file order even with repeated keys, and an empty rule stays explicit");
    Check(parsed.position && parsed.position->left == -1920 && parsed.position->top == -80,
          "saved positions support negative coordinates on both axes");
    parsed.Parse(L"[GroupOrder]\n1=\n[Window]\nTop=10\n");
    Check(!parsed.position && parsed.panel.groupOrder.empty() && parsed.assignments.empty() && parsed.panel.width == 420 && parsed.debugLogging &&
              parsed.iconMatch == L"path-guid",
          "reload resets unspecified values and requires both window coordinates");

    TrayItem icon;
    icon.path       = L"C:\\Tools=Local\\Same.exe";
    icon.process    = L"Same.exe";
    icon.ownerClass = L"FirstClass";
    icon.id         = 7;
    icon.owner      = (HWND)101;
    icon.runtime    = {1234, 1000, icon.owner, icon.id};
    icon.callback   = WM_APP + 20;
    auto key        = TrayIdentity::IconKey(icon, L"path-class-id");

    TrayConfig::Settings config;
    config.assignments[key]   = L"工具";
    const std::wstring legacy = L"[GroupLabelSizes]\n工具=18\n[GroupLabelWidths]\n工具=220\n[GroupLabelHeights]\n工具=32\n";
    WriteText(path, L"[Settings]\nDefaultGroupLabelSize=17\n" + legacy);
    bool                 saved = config.Save(path);
    TrayConfig::Settings loaded;
    loaded.Load(path);
    config.assignments[key] = L"尚未应用";
    Check(saved && loaded.assignments[key] == L"工具", "independent settings objects retain Unicode rules without shared globals");

    auto merged = ReadText(path);
    Check(merged.find(legacy) != std::wstring::npos && merged.find(L"DefaultGroupLabelSize=17") != std::wstring::npos &&
              loaded.Merge(merged) == merged,
          "saving repeatedly preserves retired label settings without duplication");
    WriteText(path, ReadText(path) + L"\n[Custom]\nValue=keep\n");
    bool positioned = config.SaveWindowPosition(path, -500, 80);
    loaded.Load(path);
    Check(positioned && loaded.assignments[key] == L"工具" && loaded.position && loaded.position->left == -500 && loaded.position->top == 80 &&
              ReadText(path).find(L"Value=keep") != std::wstring::npos,
          "saving position preserves unapplied groups and unknown settings");
    bool paused = TrayConfig::PauseFolding(path);
    loaded.Load(path);
    Check(paused && !loaded.foldIcons && loaded.position && loaded.position->left == -500 && loaded.assignments[key] == L"工具" &&
              ReadText(path).find(L"Value=keep") != std::wstring::npos,
          "restore pause changes only the folding flag");

    const std::wstring bom = L"\ufeff[Settings]\r\nFoldOriginalIcons=1\r\n[Icons]\r\n  PATH|abc = 工具\r\n";
    WriteText(path, bom);
    Check(TrayConfig::PauseFolding(path) && TrayConfig::RefineIconRule(path, L"path|abc", L"path-class|abc|x", L"工具") &&
              ReadText(path) == L"\ufeff[Settings]\r\nFoldOriginalIcons=0\r\n[Icons]\r\n  path-class|abc|x = 工具\r\n",
          "pause and refine preserve BOM, indentation, CRLF and Unicode group");
    const auto duplicateRules = bom + L"path|abc=工具\n";
    WriteText(path, duplicateRules);
    Check(!TrayConfig::RefineIconRule(path, L"path|abc", L"path-class|abc|x", L"工具") && ReadText(path) == duplicateRules,
          "conflicting icon keys cannot be replaced during refinement");

    TrayItem another   = icon;
    another.ownerClass = L"SecondClass";
    Check(TrayIdentity::IconKey(another, L"path-class-id") != key && TrayIdentity::RulePath(key) == Lower(icon.path),
          "same executable icons stay distinct and escaped paths remain readable");

    auto shortest = TrayIdentity::IconIndex({icon}, L"path-guid").Unique(0);
    auto byClass  = TrayIdentity::IconIndex({icon, another}, L"path-guid").Unique(0);
    auto sibling  = icon;
    sibling.id++;
    sibling.runtime.id++;
    auto byNumber = TrayIdentity::IconIndex({icon, sibling}, L"path-guid").Unique(0);
    Check(shortest == L"path|c:\\tools%3dlocal\\same.exe" && TrayIdentity::RulePath(shortest) == Lower(icon.path) &&
              byClass == L"path-class|c:\\tools%3dlocal\\same.exe|firstclass" && byNumber == key &&
              TrayIdentity::IconIndex({icon, icon}, L"path-guid").Unique(0).empty(),
          "automatic keys add class and then ID only when needed and reject true duplicates");
    TrayIdentity::Grouping automaticMatcher;
    auto&                  automatic = automaticMatcher.config;
    automatic.assignments[shortest]  = L"工具";
    std::vector<TrayItem> fresh      = {sibling};
    automaticMatcher.ResolveGroups(fresh);
    Check(fresh[0].group == L"工具" && fresh[0].key == shortest && TrayDiagnostics::UnmatchedRules(automatic, fresh).empty(),
          "a single-icon path survives a changed ID and is recognized in diagnostics");
    fresh = {icon, another};
    automaticMatcher.ResolveGroups(fresh);
    Check(fresh[0].pending && fresh[1].pending && fresh[0].group.empty() && fresh[1].group.empty(),
          "an ambiguous path never silently becomes a whole-program assignment");
    auto automaticPath = folder + L"\\refine.ini";
    WriteText(automaticPath, L"[Icons]\n" + shortest + L"=工具\n; keep\n[Other]\nSetting=custom\n");
    Check(TrayConfig::RefineIconRule(automaticPath, shortest, byClass, L"工具") &&
              ReadText(automaticPath) == L"[Icons]\n" + byClass + L"=工具\n; keep\n[Other]\nSetting=custom\n",
          "conflict refinement updates just the original key and preserves manual settings");
    auto beforeConflict = ReadText(automaticPath);
    Check(!TrayConfig::RefineIconRule(automaticPath, byClass, byNumber, L"已改动") && ReadText(automaticPath) == beforeConflict,
          "a concurrently changed group cannot be overwritten by refinement");

    loaded.pathAssignments[Lower(icon.path)] = L"整路径";
    TrayIdentity::Grouping matcher{loaded};
    std::vector<TrayItem>  list = {icon, icon};
    matcher.ResolveGroups(list);
    bool collision = list[0].pending && list[1].pending && list[0].group.empty();
    list           = {icon};
    matcher.ResolveGroups(list);
    Check(collision && list[0].pending && list[0].group.empty(), "ambiguous selectors remain pending instead of falling back to broad rules");

    TrayIdentity::Grouping separate{loaded};
    list = {icon};
    separate.ResolveGroups(list);
    Check(!list[0].pending && list[0].group == L"工具" && matcher.bindings.pendingRules.count(key),
          "separate matchers cannot overwrite each other's runtime confirmations");
    another = icon;
    another.runtime.started++;
    list = {another};
    separate.ResolveGroups(list);
    Check(list[0].pending && list[0].group.empty() && !TrayIdentity::SameRuntime(icon, another),
          "a restarted process cannot inherit an earlier runtime confirmation");
    separate.ForgetRule(key);
    separate.config.assignments[key] = L"重新确认";
    separate.ResolveGroups(list);
    Check(!list[0].pending && list[0].group == L"重新确认", "explicit reselection confirms a recreated icon through the module API");
    TrayItem guidIcon     = icon;
    guidIcon.usesGuid     = true;
    guidIcon.addressKnown = true;
    guidIcon.guid         = {0x12345678, 0x1234, 0x5678, {1, 2, 3, 4, 5, 6, 7, 8}};
    loaded.iconMatch      = L"path-guid";
    loaded.assignments.clear();
    loaded.assignments[TrayIdentity::IconKey(guidIcon, loaded.iconMatch)] = L"GUID";
    TrayIdentity::Grouping guidMatcher{loaded};
    list = {guidIcon};
    guidMatcher.ResolveGroups(list);
    guidIcon.owner         = (HWND)202;
    guidIcon.runtime.owner = guidIcon.owner;
    guidIcon.runtime.started++;
    list = {guidIcon};
    guidMatcher.ResolveGroups(list);
    Check(!list[0].pending && list[0].group == L"GUID", "same path and real GUID can rebind after window or process recreation");
    guidIcon.guid.Data1++;
    list = {guidIcon};
    guidMatcher.ResolveGroups(list);
    Check(list[0].group == L"整路径", "a changed GUID does not inherit the earlier per-icon assignment");
    TrayConfig::Settings auditConfig;
    TrayItem             liveIcon = icon;
    liveIcon.path                 = ExePath();
    liveIcon.usesGuid             = true;
    liveIcon.addressKnown         = true;
    liveIcon.guid                 = {0x13572468, 0x1234, 0x5678, {1, 2, 3, 4, 5, 6, 7, 8}};
    auto currentKey               = TrayIdentity::IconKey(liveIcon, L"path-guid");
    auto oldIcon                  = liveIcon;
    oldIcon.guid.Data1++;
    auto oldKey                     = TrayIdentity::IconKey(oldIcon, L"path-guid");
    auditConfig.assignments[oldKey] = L"工具";
    auto outdated                   = TrayDiagnostics::UnmatchedRules(auditConfig, {liveIcon});
    Check(outdated.size() == 1 && outdated[0].reason.find(L"已经变化") != std::wstring::npos,
          "diagnostics detects changed identity under an existing executable path");
    std::wstring error;
    auto         draft   = auditConfig;
    bool         rebound = outdated.size() == 1 && TrayDiagnostics::Rebind(draft, outdated[0], liveIcon, {liveIcon}, error);
    Check(rebound && draft.assignments[currentKey] == L"工具" && !draft.assignments.count(oldKey) && auditConfig.assignments.count(oldKey),
          "rebind preserves group, removes old key and leaves original settings untouched");
    auto duplicate          = liveIcon;
    duplicate.owner         = (HWND)303;
    duplicate.runtime.owner = duplicate.owner;
    draft                   = auditConfig;
    Check(!TrayDiagnostics::Rebind(draft, outdated[0], liveIcon, {liveIcon, duplicate}, error) && draft.assignments == auditConfig.assignments,
          "ambiguous destination cannot be rebound or mutate the draft");
    auto restarted = liveIcon;
    restarted.runtime.started++;
    Check(!TrayDiagnostics::Rebind(draft, outdated[0], liveIcon, {restarted}, error), "a recreated destination is rejected before rebind");
    draft.assignments[currentKey] = L"已有规则";
    Check(!TrayDiagnostics::Rebind(draft, outdated[0], liveIcon, {liveIcon}, error) && draft.assignments[currentKey] == L"已有规则",
          "rebind never overwrites an existing destination rule");
    draft                     = auditConfig;
    draft.assignments[oldKey] = L"";
    auto excluded             = TrayDiagnostics::UnmatchedRules(draft, {liveIcon});
    Check(excluded.size() == 1 && TrayDiagnostics::Rebind(draft, excluded[0], liveIcon, {liveIcon}, error) && draft.assignments.count(currentKey) &&
              draft.assignments[currentKey].empty(),
          "explicit ungroup exclusions survive rebind");
    Check(TrayDiagnostics::UnmatchedRules(draft, {liveIcon}).empty(), "an active per-icon rule is not listed as outdated");
    draft.assignments[L"path-id|c:\\nonexistent-traygroups-test\\missing.exe|9"] = L"旧规则";
    auto inactive                                                                = TrayDiagnostics::UnmatchedRules(draft, {liveIcon});
    Check(inactive.size() == 1 && inactive[0].reason.find(L"未启用") != std::wstring::npos,
          "inactive matching modes are explained instead of automatically migrated");
    TrayDiagnostics::Remove(draft, inactive[0]);
    auto details = TrayDiagnostics::IconDetails(liveIcon, L"path-guid", true);
    Check(details.find(TrayIdentity::GuidKey(liveIcon.guid)) != std::wstring::npos && details.find(currentKey) != std::wstring::npos,
          "icon details contain real GUID and the current exact matching key");
    liveIcon.usesGuid     = false;
    liveIcon.addressKnown = false;
    Check(TrayDiagnostics::IconDetails(liveIcon, L"path-guid", true).find(L"未取得") != std::wstring::npos,
          "unknown registration is not falsely labelled as an icon without GUID");
    liveIcon.state |= TBSTATE_HIDDEN;
    liveIcon.group = L"工具";
    liveIcon.runtime.id = liveIcon.id + 1;
    Check(TrayDiagnostics::IconDetails(liveIcon, L"path-guid", true).find(L"无法核对原程序回调") != std::wstring::npos,
          "details reject a stale callback identity just like the tray panel");
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    {
        NativeHandles::Handle first(event);
        NativeHandles::Handle second(std::move(first));
        Check(!first && second, "handle move transfers sole ownership");
    }
    DWORD flags = 0;
    Check(!GetHandleInformation(event, &flags), "handle is closed automatically on scope exit");
    void* remote = nullptr;
    {
        NativeHandles::RemoteBuffer buffer(GetCurrentProcess(), 4096);
        remote = buffer.Get();
    }
    MEMORY_BASIC_INFORMATION info = {};
    Check(remote && VirtualQueryEx(GetCurrentProcess(), remote, &info, sizeof(info)) && info.State == MEM_FREE,
          "remote allocation is released automatically");
    DWORD iconBaseline = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    bool  copied = false, moved = false;
    {
        TrayItem original;
        original.image              = CopyIcon(LoadIconW(nullptr, MAKEINTRESOURCEW(32512)));
        TrayItem copy               = original;
        copied                      = copy.image && copy.image != original.image;
        HICON    transferred        = copy.image;
        TrayItem move               = std::move(copy);
        moved                       = move.image == transferred && !copy.image;
        std::vector<TrayItem> owned = {original, move};
        original.image              = nullptr;
        ICONINFO imageInfo          = {};
        copied &= GetIconInfo(owned[0].image, &imageInfo) != FALSE;
        if (imageInfo.hbmColor)
            DeleteObject(imageInfo.hbmColor);
        if (imageInfo.hbmMask)
            DeleteObject(imageInfo.hbmMask);
    }
    Check(copied && moved && GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) == iconBaseline,
          "icon copies own independent handles, moves transfer ownership and vector destruction leaks no icons");
    TrayConfig::Settings compactDefaults;
    Check(compactDefaults.panel.width == 420 && compactDefaults.panel.iconSize == 28 && compactDefaults.panel.columns == 4 &&
              compactDefaults.panel.showNames && compactDefaults.panel.showCapture,
          "native panel defaults retain width, icon size, four columns, names and capture footer");
    compactDefaults.panel.groupOrder  = {L"连接服务", L"效率工具", L"影音娱乐"};
    compactDefaults.panel.width       = 480;
    compactDefaults.panel.showCapture = false;
    compactDefaults.Save(path);
    TrayConfig::Settings compactLoaded;
    compactLoaded.Load(path);
    Check(compactLoaded.panel.groupOrder == compactDefaults.panel.groupOrder && compactLoaded.panel.width == 480 && !compactLoaded.panel.showCapture,
          "panel dimensions, footer visibility and group order persist through config save and reload");
    WriteText(path, L"[Panel]\nWidth=9\nRadius=900\nIconSize=900\nColumns=0\nAccent=broken\n[GroupOrder]\n1=连接服务\n2=连接服务\n3=效率工具\n");
    compactLoaded.Load(path);
    Check(compactLoaded.panel.width == 340 && compactLoaded.panel.iconSize == 44 && compactLoaded.panel.columns == 3 &&
              compactLoaded.panel.groupOrder.size() == 2,
          "invalid panel values are bounded and duplicate group order entries are ignored");
    DeleteFileW(path.c_str());
    return passed ? 0 : 1;
}
