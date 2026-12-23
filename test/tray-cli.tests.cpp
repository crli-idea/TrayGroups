// 链接实际托盘会话，不链接主窗口和界面。用样例图标验证显示与转发规则。
#include "../src/common/Win32.h"

#include "../src/app/AppEvents.h"
#include "../src/app/SettingsDraft.h"
#include "../src/app/TrayCli.h"
#include "../src/common/TraySupport.h"
#include <algorithm>
#include <cstdio>

namespace {
using namespace TrayPanel;
using Icons     = std::vector<TrayItem>;
unsigned checks = 0, failures = 0;
void     Check(bool ok, const char* label) {
    ++checks;
    failures += !ok;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
}
TrayItem Icon(UINT id, const wchar_t* name, bool registered = true) {
    TrayItem icon;
    icon.process      = std::wstring(name) + L".exe";
    icon.path         = L"C:\\Demo\\" + icon.process;
    icon.ownerClass   = name;
    icon.owner        = (HWND)(ULONG_PTR)(1000 + id);
    icon.id           = id;
    icon.runtime      = {2000 + id, 3000 + id, icon.owner, id};
    icon.callback     = WM_APP + 1;
    icon.addressKnown = registered;
    icon.state        = TBSTATE_HIDDEN;
    return icon;
}
Icons Desktop() {
    Icons icons;
    for (auto name : {L"one", L"two", L"three", L"four", L"five", L"six"})
        icons.push_back(Icon((UINT)icons.size() + 1, name));
    for (UINT n = 7; n <= 12; ++n)
        icons.push_back(Icon(n, L"tools", false));
    icons.push_back(Icon(13, L"shell", false));
    icons.push_back(Icon(14, L"monitor", false));
    auto sibling       = Icon(15, L"shell");
    sibling.usesGuid   = true;
    sibling.guid.Data1 = 3;
    sibling.state      = 0;
    icons.push_back(sibling);
    icons.push_back(Icon(16, L"ignore"));
    icons.push_back(Icon(17, L"visible"));
    icons.back().state = 0;
    icons.push_back(Icon(18, L"silent"));
    icons.back().callback = 0;
    icons.front().tip     = L"工具 \"A\"\\B\t🌐\r\nsecond line";
    return icons;
}

// 箭头关闭时仍能查询两个 GUID。展开后返回失败，复现同一桌面从 14 变 12 的问题。
HRESULT Closed(HWND owner, UINT, const GUID& guid) {
    if (owner)
        return E_FAIL;
    return guid.Data1 == 0x11111111 || guid.Data1 == 0x22222222 ? S_FALSE : E_FAIL;
}
HRESULT Missing(HWND, UINT, const GUID&) {
    return E_FAIL;
}
bool Valid(const TrayItem&) {
    return true;
}
const Probe closed{false, Closed, Valid}, opened{true, Missing, Valid};
struct Scenario : TrayIdentity::Grouping {
    Icons previous;
    Icons Scan(Icons icons, Probe probe) {
        auto current = UniqueIcons(std::move(icons));
        ResolveGroups(current);
        ResolveHints(current, config, previous, probe);
        previous = current;
        return current;
    }
};

static auto OrderedIds(const Model& model) {
    std::vector<UINT> ids;
    for (const auto& icon : model.icons)
        ids.push_back(icon.id);
    return ids;
}
void PanelCases(Scenario scenario) {
    auto list  = scenario.Scan(Desktop(), closed);
    auto model = Build(list, scenario.config);
    TraySession session;
    session.rules = scenario;
    session.icons = list;
    for (auto& icon : session.icons)
        icon.image = CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
    auto panel = session.PreparePanel();
    Check(panel.count == 14 && OrderedIds(panel) == OrderedIds(model) && panel.icons[6].group == model.rows[6].group &&
              session.icons[12].group.empty() && !panel.icons[6].addressKnown && session.recovery.records.empty(),
          "headless session prepares the CLI order without claiming the candidate or changing the live group");
    session.icons.clear();
    Check(panel.icons.size() == list.size() && panel.icons[8].tip == list.front().tip && panel.icons[8].runtime == list.front().runtime &&
              panel.icons[8].image, "displayed snapshot retains its tooltip, image and click identity across refreshes");
    Check(model.count == 14 && model.groups.size() == 3 && model.groups[0].name == L"工具" && model.groups[1].name == L"系统" &&
              model.groups[2].name == L"常用",
          "saved order with empty groups omitted");
    Check(model.rows[6].status == Status::Candidate && model.rows[7].status == Status::Candidate && !list[12].addressKnown && !list[12].usesGuid &&
              list[12].group.empty(),
          "a display candidate never grants a GUID or recovery ownership");
    auto inferred = list[12];
    ApplyHint(inferred, scenario.config);
    Check(inferred.matchStatus.find(L"推测匹配") != std::wstring::npos && inferred.group == model.rows[6].group && !inferred.usesGuid &&
              !inferred.addressKnown && !CanFold(inferred) && std::wstring(Reason(model.rows[6].status)) == L"guid-candidate",
          "inferred matches label the display copy and keep the original CLI reason");
    Check(model.rows[14].status == Status::NoRule && model.rows[15].status == Status::NoRule && model.rows[16].status == Status::Visible &&
              model.rows[17].status == Status::NoCallback,
          "same-path sibling, explicit exclusions, visible icons and missing callbacks stay out");
    auto again = scenario.Scan(Desktop(), opened);
    auto next  = Build(again, scenario.config);
    Check(next.count == 14 && OrderedIds(model) == OrderedIds(next), "opening overflow retains the identical icons and order");
    auto failed = scenario;
    auto absent = failed.Scan(Desktop(), {false, Missing, Valid});
    Check(Build(absent, failed.config).count == 12, "a closed overflow cannot reuse failed GUIDs");
    auto cold = scenario;
    cold.previous.clear();
    Check(Build(cold.Scan(Desktop(), opened), cold.config).count == 12, "cold start with no evidence cannot guess a GUID");
    auto denied = scenario.Scan(Desktop(), {true, Missing, [](const TrayItem&) { return false; }});
    Check(Build(denied, scenario.config).count == 12, "failed command validation rejects cached hints");
    auto  reset   = scenario.Scan(Desktop(), closed);
    auto  visible = scenario;
    Probe positive{true, [](HWND owner, UINT, const GUID&) { return owner ? E_FAIL : S_OK; }, Valid};
    Check(Build(visible.Scan(Desktop(), positive), visible.config).count == 12, "a visible GUID does not inherit a hidden candidate");
    auto changed = scenario;
    changed.config.assignments.erase(reset[12].panelHint);
    changed.config.assignments[L"path-guid|c:\\demo\\shell.exe|33333333-3333-4333-8333-333333333333"] = L"新规则";
    Check(changed.Scan(Desktop(), opened)[12].panelHint.empty(), "changed GUID rule invalidates the old candidate");
    auto conflict = Desktop();
    conflict.push_back(Icon(19, L"shell", false));
    Check(scenario.Scan(conflict, closed)[12].panelHint.empty(), "two unknown icons under one path cannot share one rule");
    auto excluded                                                              = scenario;
    excluded.config.assignments[L"path-class-id|c:\\demo\\shell.exe|shell|13"] = L"";
    Check(excluded.Scan(Desktop(), closed)[12].panelHint.empty(), "explicit ungroup beats an otherwise unique GUID hint");
    auto duplicate                                                                                      = scenario;
    duplicate.config.assignments[L"path-guid|c:\\demo\\other.exe|11111111-1111-4111-8111-111111111111"] = L"其他";
    Check(duplicate.Scan(Desktop(), closed)[12].panelHint.empty(), "same GUID in two path rules is ambiguous");
    auto samePath = Desktop();
    samePath.push_back(Icon(41, L"one"));
    auto pending = scenario.Scan(samePath, closed);
    auto pendingModel = Build(pending, scenario.config);
    auto first = std::ranges::find(pendingModel.icons, 1u, &TrayItem::id);
    Check(pending[0].pending && pending.back().pending && first != pendingModel.icons.end() &&
              pendingModel.rows[first - pendingModel.icons.begin()].status == Status::Pending,
          "new path collision blocks both icons until the rule is refined");
    auto item   = list.front();
    auto other  = item;
    other.state = 0;
    for (auto locations : {Icons{item, other}, Icons{other, item}}) {
        auto unique = UniqueIcons(std::move(locations));
        Check(unique.size() == 1 && Build(unique, scenario.config).count == 0, "duplicate toolbar locations prefer the visible one in either order");
    }
    Check(CanFold(other) && !CanFold(item), "only a visible assigned registration can be folded");
    other.callback = 0;
    Check(!CanFold(other), "never hide an icon with no callback");
}

// 同一批图标的工具栏顺序会变化，核对每个 ID 对应的组，避免数量正确但对象错位。
void RefreshCases(Scenario scenario) {
    auto desktop = Desktop();
    bool stable  = true;
    for (size_t n = 0; n < desktop.size(); ++n) {
        std::rotate(desktop.begin(), desktop.begin() + 1, desktop.end());
        auto scan  = scenario.Scan(desktop, n % 2 ? opened : closed);
        auto model = Build(scan, scenario.config);
        stable &= model.count == 14;
        for (size_t i = 0; i < scan.size(); ++i) {
            UINT        id  = model.icons[i].id;
            const auto& row = model.rows[i];
            stable &= row.Shown() == (id <= 14);
            if (id <= 14)
                stable &= row.group == (id <= 6 ? L"常用" : id <= 12 ? L"工具" : L"系统");
        }
    }
    Check(stable, "18 reordered desktop snapshots keep the same IDs in the same groups");
    auto changed     = Desktop();
    changed[0].state = 0;
    auto revealed    = scenario.Scan(changed, closed);
    Check(Build(revealed, scenario.config).count == 13 && CanFold(revealed[0]),
          "an app revealing its icon leaves T until Windows confirms the next fold");
    auto folded = scenario.Scan(Desktop(), closed);
    Check(Build(folded, scenario.config).count == 14 && !CanFold(folded[0]), "a confirmed fold brings the original tile back exactly once");
    auto lost = Desktop();
    lost.erase(lost.begin() + 12);
    auto missing    = scenario.Scan(lost, opened);
    auto reappeared = scenario.Scan(Desktop(), opened);
    Check(Build(missing, scenario.config).count == 13 && reappeared[12].panelHint.empty(),
          "removal drops cached evidence even when the same handle comes back");
    auto empty = Build({}, scenario.config);
    Check(!empty.count && empty.groups.empty() && OrderedIds(empty).empty(), "an empty desktop has no stale rows or empty headings");
}

void EditCases() {
    using namespace TrayIdentity;
    Icons siblings{Icon(10, L"shared"), Icon(20, L"shared"), Icon(30, L"shared")};
    siblings[2].ownerClass = L"second";
    auto reversed = siblings;
    std::reverse(reversed.begin(), reversed.end());
    Grouping batch;
    Check(batch.Assign(Scope::Icon, L"组", {0, 2}, siblings, reversed) == EditResult::Applied &&
              batch.config.assignments.count(IconKey(siblings[0], L"path-class-id")) &&
              batch.config.assignments.count(IconKey(siblings[2], L"path-class")),
          "a reordered live scan assigns the shortest unique key for each selected icon");
    batch.ResolveGroups(reversed);
    Check(reversed[0].group == L"组" && reversed[1].group.empty() && reversed[2].group == L"组",
          "a sibling in the same class stays ungrouped after a multi-selection");
    auto prior = batch;
    reversed.pop_back();
    Check(batch.Assign(Scope::Icon, L"变更", {2, 0}, siblings, reversed) == EditResult::Changed &&
              !batch.RulesDiffer(prior) && batch.bindings == prior.bindings,
          "losing a sibling while editing rejects all changes without stale matches");
    siblings.push_back(Icon(40, L"other"));
    const auto otherKey = IconKey(siblings.back(), L"path");
    batch.config.assignments[otherKey] = L"保留";
    batch.config.pathAssignments[L"d:\\other\\shared.exe"] = L"覆盖";
    batch.config.pathAssignments[L"d:\\other\\other.exe"] = L"保留";
    batch.ResolveGroups(siblings);
    Check(batch.Assign(Scope::Program, L"所有", {0, 1, 2}, siblings, {}) == EditResult::Applied &&
              batch.config.programAssignments.size() == 1 && batch.config.programAssignments.at(L"shared.exe") == L"所有" &&
              batch.config.pathAssignments.size() == 1 && batch.config.pathAssignments.count(L"d:\\other\\other.exe") &&
              batch.config.assignments.size() == 1 && batch.config.assignments.count(otherKey) &&
              batch.bindings.ruleBindings.size() == 1 && batch.bindings.ruleBindings.at(otherKey) == siblings.back().runtime,
          "a batch program assignment drops covered paths and bindings while retaining unrelated rules");
    Icons      shown{Icon(1, L"one"), Icon(2, L"two")};
    Grouping   running;
    const auto key                  = IconKey(shown.front(), L"path");
    running.config.assignments[key] = L"原分组";
    running.ResolveGroups(shown);
    SettingsDraft session{running};
    auto&         draft    = session.draft;
    auto          conflict = shown;
    conflict.push_back(Icon(3, L"one"));
    draft.Preview(conflict);
    Check(conflict[0].pending && draft.bindings == running.bindings, "preview detects a conflict without recording it");
    draft.ResolveGroups(conflict);
    Check(draft.bindings.pendingRules.count(key) && running.bindings.pendingRules.empty(),
          "edits to the copied session cannot change the resident bindings");
    auto changes = session.Prepare(running, true);
    Check(changes.refreshTray && !changes.saveConfig, "binding-only changes need a refresh without rewriting the INI");
    draft      = running;
    auto moved = shown;
    ++moved[1].runtime.started;
    auto result = draft.Assign(Scope::Icon, L"新分组", {0, 1}, shown, moved);
    Check(result == EditResult::Changed && !draft.RulesDiffer(running) && draft.bindings == running.bindings,
          "a stale second selection rejects the entire batch including the first valid row");
    auto missing = shown;
    missing[1].path.clear();
    Check(draft.Assign(Scope::Path, L"新分组", {0, 1}, missing, {}) == EditResult::MissingPath && !draft.RulesDiffer(running),
          "missing paths reject the batch before removing narrower rules");
    draft.Assign(Scope::Path, L"路径", {0}, shown, {});
    draft.Preview(shown);
    Check(draft.config.assignments.empty() && draft.bindings.ruleBindings.empty() && shown[0].group == L"路径",
          "path scope replaces narrower rules and their bindings");
    draft.Assign(Scope::Program, L"程序", {0}, shown, {});
    draft.Preview(shown);
    Check(draft.config.pathAssignments.empty() && shown[0].group == L"程序", "program scope replaces prior path rules");
    draft.Assign(Scope::Icon, L"", {0}, shown, shown);
    draft.Preview(shown);
    Check(draft.config.assignments.count(key) && shown[0].group.empty(), "explicit ungroup overrides a program assignment");
    changes = session.Prepare(running, true);
    Check(changes.refreshTray && changes.saveConfig, "group edits require both saving and refreshing");
    draft                   = running;
    running.config.position = TrayConfig::WindowPosition{-950, 0};
    ++draft.config.panel.columns;
    changes = session.Prepare(running, false);
    Check(changes.saveConfig && !changes.refreshTray && draft.config.position && draft.config.position->left == -950 && !draft.config.debugLogging,
          "appearance changes keep the latest window position and log switch without touching the tray");
}

void EventCases() {
    using namespace AppEvents;
    Check(Decode(WM_LBUTTONUP) == Action::Ignore && Decode(WM_RBUTTONUP) == Action::Ignore, "T rejects unversioned notifications");
    auto v4 = [](UINT event) { return Decode(MAKELPARAM(event, 1)); };
    Check(v4(WM_LBUTTONUP) == Action::Ignore && v4(NIN_SELECT) == Action::TogglePanel && v4(NIN_KEYSELECT) == Action::TogglePanel,
          "v4 mouse and keyboard activate T once");
    Check(v4(WM_RBUTTONUP) == Action::Ignore && v4(WM_CONTEXTMENU) == Action::OpenMenu, "v4 right click opens one menu");
    Check(Decode(MAKELPARAM(NIN_SELECT, 7)) == Action::Ignore, "foreign tray IDs are ignored");
    using Timers = std::vector<UINT_PTR>;
    auto tick = [](bool running, bool editing) {
        Timers active;
        for (auto id : Timers{CaptureTimer::IntegratedTimer, RestoreTimer, ReFoldTimer, RefreshTimer, 4, ResourceTimer})
            if (auto timer = Timer(id, running, editing))
                active.push_back(timer);
        return active;
    };
    Check(tick(true, false) == Timers{CaptureTimer::IntegratedTimer, RestoreTimer, ReFoldTimer, RefreshTimer},
          "host handles only its own timers");
    Check(tick(true, true) == Timers{CaptureTimer::IntegratedTimer, RestoreTimer, ReFoldTimer},
          "editing suspends refresh but keeps capture and refold scheduled");
    Check(tick(false, false) == Timers{RestoreTimer} && tick(false, true) == Timers{RestoreTimer}, "only restoration retries survive shutdown");
}

void ClickCases(Scenario scenario) {
    scenario.Scan(Desktop(), closed);
    auto       selected = scenario.previous[12];
    const auto reject   = [&](auto change, const char* name) {
        auto scan = Desktop();
        change(scan[12]);
        auto next = scenario;
        auto live = next.Scan(std::move(scan), opened);
        Check(live[12].panelHint.empty() && !ClickTarget(selected, live), name);
    };
    reject([](auto& i) { ++i.runtime.started; }, "recycled PID and HWND cannot receive a stale click");
    reject([](auto& i) { ++i.runtime.pid; }, "a different process cannot inherit an old click");
    reject([](auto& i) { ++i.callback; }, "callback replacement invalidates both hint and click");
    reject([](auto& i) { i.owner = i.runtime.owner = (HWND)99; }, "window replacement invalidates the old target");
    reject([](auto& i) { i.path += L".other"; }, "same filename in another path is a different target");
    reject([](auto& i) { i.ownerClass += L".new"; }, "window class change invalidates the target");
    reject([](auto& i) { i.runtime.id = ++i.id; }, "changed numeric ID is not the old target");
    Check(!ClickTarget(selected, {}) && !ClickTarget(selected, {selected, selected}), "missing and ambiguous click targets are rejected");
    Icons live{selected};
    live.front().tip     = L"new dynamic title";
    live.front().version = 4;
    Check(ClickTarget(selected, live) == &live.front(), "dynamic tip and protocol updates keep the same callback target");
    // 需要位置的条件只来自协议、可见性、分组和恢复记录，程序名任意。
    TraySession session;
    auto icon = Icon(91, L"arbitrary");
    icon.group = L"Tools";
    const Probe arrow{false, [](HWND, UINT, const GUID&) { return S_FALSE; }, Valid};
    const Probe visible{true, [](HWND, UINT, const GUID&) { return S_OK; }, Valid};
    Check(!session.NeedsClickAnchor(icon, arrow), "never reveal an icon without ownership");
    session.recovery.records.push_back({icon.runtime, true, icon.path, icon.ownerClass, icon.callback});
    Check(!session.NeedsClickAnchor(icon, arrow), "an originally hidden record does not grant ownership");
    session.recovery.records.front().originalHidden = false;
    Check(session.NeedsClickAnchor(icon, arrow) && session.NeedsClickAnchor(icon, opened) && !session.NeedsClickAnchor(icon, visible),
          "only a missing real position requires a temporary reveal");
    auto direct = [&](auto change) {
        auto other = icon;
        change(other);
        return !session.NeedsClickAnchor(other, arrow);
    };
    Check(direct([](auto& i) { i.version = 4; }) && direct([](auto& i) { i.version = 3; }) && direct([](auto& i) { i.usesGuid = true; }),
          "v3, v4 and GUID clicks stay direct");
    Check(direct([](auto& i) { i.state = 0; }) && direct([](auto& i) { i.pending = true; }) && direct([](auto& i) { i.group.clear(); }) &&
              direct([](auto& i) { i.addressKnown = false; }) && direct([](auto& i) { ++i.runtime.started; }),
          "visible, ambiguous, ungrouped and stale targets never change visibility");
    session.SetPhase(TraySession::Phase::Stopping);
    Check(!session.NeedsClickAnchor(icon, arrow), "shutdown forbids temporary reveals");
    // 期望值来自鼠标事件语义，不调用生成函数计算期望序列。
    for (UINT version : {0U, 3U, 4U}) {
        UINT                           up       = version == 4 ? NIN_SELECT : WM_LBUTTONUP;
        std::vector<std::vector<UINT>> expected = {{WM_MOUSEMOVE, WM_LBUTTONDOWN, up},
                                                   {WM_MOUSEMOVE, WM_LBUTTONDOWN, up, WM_LBUTTONDBLCLK},
                                                   {WM_MOUSEMOVE, WM_RBUTTONDOWN, WM_RBUTTONUP}};
        if (version < 4)
            expected[1].push_back(WM_LBUTTONUP);
        if (version >= 3)
            expected[2].push_back(WM_CONTEXTMENU);
        for (int action = 0; action < 3; ++action) {
            auto actual = CallbackSequence(17, version, action, {-950, 630});
            bool ok     = actual.size() == expected[action].size();
            for (size_t i = 0; ok && i < actual.size(); ++i) {
                auto [w, l] = actual[i];
                if (version == 4)
                    ok = (short)LOWORD(w) == -950 && (short)HIWORD(w) == 630 && HIWORD(l) == 17 && LOWORD(l) == expected[action][i];
                else
                    ok = w == 17 && (UINT)l == expected[action][i];
            }
            const char* actions[] = {"left", "double", "right"};
            auto label = "v" + std::to_string(version) + (version == 4 ? " negative coordinates, " : " legacy ID, ") + actions[action] + " click";
            Check(ok, label.c_str());
        }
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 3)
        return 2;
    Scenario scenario;
    scenario.config.Load(argv[1]);
    if (argc == 3) {
        std::wstring option = argv[2];
        if (option != L"--panel" && option != L"--list")
            return 2;
        scenario.Scan(Desktop(), closed);
        auto icons = scenario.Scan(Desktop(), opened);
        return TrayCli::Output(TrayCli::Report(icons, scenario.config, option == L"--panel"));
    }
    PanelCases(scenario);
    RefreshCases(scenario);
    EditCases();
    EventCases();
    ClickCases(scenario);
    std::printf("Tray CLI checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}
