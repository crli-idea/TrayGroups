#pragma once

// 图标在 TrayGroups 启动前就隐藏，注册快照和本程序的恢复文件均没有此记录。
static bool PreHiddenPanelRegression(std::wstring& report) {
    bool passed = true;
    auto check  = [&](bool ok, const wchar_t* name) {
        passed &= ok;
        report += (ok ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
    };
    auto previous        = app.tray.rules.config;
    auto previousState   = app.tray.rules.bindings;
    app.tray.rules.config     = TrayConfig::Settings{};
    app.tray.rules.bindings   = {};
    testingOwnIcons      = true;
    NOTIFYICONDATAW icon = {};
    icon.cbSize          = sizeof(icon);
    icon.hWnd            = app.window;
    icon.uID             = 722;
    icon.uFlags          = NIF_STATE | NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.dwStateMask = icon.dwState = NIS_HIDDEN;
    icon.hIcon                      = LoadIconW(nullptr, IDI_INFORMATION);
    icon.uCallbackMessage           = ActCallback;
    wcscpy_s(icon.szTip, L"Originally hidden test");
    auto find = [&]() {
        for (auto& item : app.tray.ReadTray(false))
            if (item.owner == app.window && item.id == icon.uID)
                return item;
        return TrayItem{};
    };
    check(Shell_NotifyIconW(NIM_ADD, &icon), L"register isolated initially hidden icon");
    auto first                        = find();
    auto key                          = IconKey(first, L"path-class-id");
    app.tray.rules.config.assignments[key] = L"隐藏";
    app.Handle(app.window, WM_APP + 8, 1, 1);
    check(first.runtime.Valid() && !first.addressKnown && app.panel.icons.size() == 1 && SameRuntime(first, app.panel.icons[0]) && !app.tray.OwnsHidden(first),
          L"T includes the matched pre-hidden icon without claiming recovery ownership");
    for (int action : {0, 1, 2}) {
        if (!app.panel.window)
            app.ShowGroups();
        testEvents.clear();
        app.panel.PerformTile(0, action);
        auto expected = CallbackSequence(icon.uID, 0, action, {});
        check(PumpUntil(expected.size()) && testEvents == expected, L"pre-hidden icon receives the original callback sequence");
        app.panel.Close();
    }
    auto invalid = first;
    ++invalid.callback;
    check(!app.Forward(invalid, 0, {}) && !app.tray.OwnsHidden(first) && (find().state & TBSTATE_HIDDEN),
          L"reject a changed callback and leave the pre-hidden registration untouched");
    app.tray.rules.config.assignments[key].clear();
    app.ShowGroups();
    check(app.panel.icons.empty(), L"explicit ungroup excludes a pre-hidden icon");
    app.panel.Close();
    Shell_NotifyIconW(NIM_DELETE, &icon);
    icon.uID++;
    icon.uFlags |= NIF_GUID;
    CoCreateGuid(&icon.guidItem);
    check(Shell_NotifyIconW(NIM_ADD, &icon), L"register a pre-hidden random GUID");
    auto guidIcon                = find();
    auto configured              = guidIcon;
    configured.usesGuid          = true;
    configured.guid              = icon.guidItem;
    auto guidKey                 = IconKey(configured, L"path-guid");
    app.tray.rules.config.assignments = {{guidKey, L"隐藏"}};
    app.ShowGroups();
    check(!guidIcon.addressKnown && app.panel.icons.size() == 1 && !app.panel.icons[0].addressKnown && !app.panel.icons[0].usesGuid &&
              app.panel.icons[0].key == guidKey && !app.tray.OwnsHidden(guidIcon) && find().group.empty(),
          L"single GUID candidate is display-only and never changes matching or recovery");
    app.panel.Close();
    auto second = icon;
    second.uID++;
    CoCreateGuid(&second.guidItem);
    check(Shell_NotifyIconW(NIM_ADD, &second), L"register another hidden GUID for the same path");
    app.ShowGroups();
    check(app.panel.icons.empty(), L"two unresolved icons cannot inherit one configured GUID");
    app.panel.Close();
    Shell_NotifyIconW(NIM_DELETE, &second);
    auto other = configured;
    other.path += L".other";
    auto duplicate                          = IconKey(other, L"path-guid");
    app.tray.rules.config.assignments[duplicate] = L"其他";
    app.ShowGroups();
    check(app.panel.icons.empty(), L"do not infer the same GUID for two different program paths");
    app.panel.Close();
    app.tray.rules.config.assignments.erase(duplicate);
    app.tray.rules.config.assignments[IconKey(guidIcon, L"path-class-id")] = L"";
    app.ShowGroups();
    check(app.panel.icons.empty(), L"GUID candidate cannot override explicit ungroup");
    app.panel.Close();
    Shell_NotifyIconW(NIM_DELETE, &icon);
    check(!app.Forward(guidIcon, 0, {}), L"deleted pre-hidden icon cannot receive clicks");
    testingOwnIcons = false;
    KillTimer(app.window, ReFoldTimer);
    app.refoldAttempts = 0;
    app.tray.icons.clear();
    app.tray.rules.config   = previous;
    app.tray.rules.bindings = previousState;
    return passed;
}

static bool WhiteIconContrast() {
    // 模拟透明底白色托盘图标，核对边缘留白、衬底和图案本身三处像素。
    BYTE mask[32], white[32] = {};
    memset(mask, 0xff, sizeof(mask));
    for (int y = 4; y < 12; ++y) {
        mask[y * 2] = white[y * 2 + 1] = 0xf0;
        mask[y * 2 + 1] = white[y * 2] = 0x0f;
    }
    NativeHandles::Icon      icon(CreateIcon(nullptr, 16, 16, 1, 1, mask, white));
    UiStyle::IconPainter     painter(32, 16);
    auto                     images = ImageList_Create(32, 32, ILC_COLOR24, 1, 1);
    NativeHandles::ScreenDC  screen;
    NativeHandles::MemoryDC  dc(screen);
    NativeHandles::GdiObject bitmap(CreateCompatibleBitmap(screen, 32, 32));
    NativeHandles::Selection selected(dc, bitmap);
    bool visible = painter.Add(images, icon) == 0 && ImageList_Draw(images, 0, dc, 0, 0, ILD_NORMAL) && GetPixel(dc, 1, 1) == UiStyle::White &&
                   GetPixel(dc, 6, 6) == UiStyle::Muted && GetPixel(dc, 16, 16) == UiStyle::White;
    // 白色图案附带小标记时，既要保留标记，也要能看清白色主体。
    white[8 * 2] &= 0xfe;
    NativeHandles::Icon marked(CreateIcon(nullptr, 16, 16, 1, 1, mask, white));
    visible &= painter.Add(images, marked) == 1 && ImageList_Draw(images, 1, dc, 0, 0, ILD_NORMAL) && GetPixel(dc, 6, 6) == UiStyle::Muted &&
               GetPixel(dc, 15, 16) == RGB(0, 0, 0) && GetPixel(dc, 16, 16) == UiStyle::White;
    // 只有少量黑色像素的细线图标不应加深色衬底。
    memset(white, 0, sizeof(white));
    memset(mask, 0xff, sizeof(mask));
    mask[8 * 2] = 0xfe;
    NativeHandles::Icon dot(CreateIcon(nullptr, 16, 16, 1, 1, mask, white));
    visible &= painter.Add(images, dot) == 2 && ImageList_Draw(images, 2, dc, 0, 0, ILD_NORMAL) && GetPixel(dc, 6, 6) == UiStyle::White &&
               GetPixel(dc, 15, 16) == RGB(0, 0, 0);
    ImageList_Destroy(images);
    return visible;
}

static bool NativePanelRegression(std::wstring& report) {
    bool ok    = true;
    auto check = [&](bool value, const wchar_t* name) {
        report += (value ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
        ok &= value;
    };
    check(WhiteIconContrast(), L"light icons retain their badges and sparse dark marks stay on white");
    auto previous      = app.tray.rules.config;
    auto previousState = app.tray.rules.bindings;
    app.tray.icons.clear();
    app.tray.rules.config = TrayConfig::Settings{};
    TrayItem eligible;
    eligible.state        = TBSTATE_HIDDEN;
    eligible.addressKnown = true;
    eligible.group        = L"效率工具";
    eligible.owner        = app.window;
    eligible.runtime      = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), app.window, 0};
    eligible.path         = ExePath();
    eligible.callback     = ActCallback;
    auto ungrouped        = eligible;
    ungrouped.group.clear();
    const wchar_t* groups[] = {L"效率工具", L"影音娱乐", L"连接服务"};
    for (int n = 0; n < 12; ++n) {
        auto item    = eligible;
        item.process = L"示例 " + std::to_wstring(n + 1);
        item.tip     = item.process;
        item.group   = groups[n < 5 ? 0 : n < 8 ? 1 : 2];
        item.image   = CopyIcon(app.icon);
        app.tray.icons.push_back(std::move(item));
        app.tray.rules.config.programAssignments[app.tray.icons.back().process] = app.tray.icons.back().group;
    }
    ungrouped.image = CopyIcon(app.icon);
    app.tray.icons.push_back(std::move(ungrouped));
    // 锚定主屏，避免鼠标停在副屏时两轮缩放测试都使用副屏的 96 DPI。
    const POINT anchor = {100, 100};
    app.OpenTrayPanel(anchor);
    RedrawWindow(app.panel.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    wchar_t cls[64] = {};
    GetClassNameW(app.panel.list, cls, 64);
    check(!wcscmp(cls, WC_LISTVIEWW) && ListView_IsGroupViewEnabled(app.panel.list) && ListView_GetItemCount(app.panel.list) == 12 &&
              ListView_GetGroupCount(app.panel.list) == (int)app.tray.rules.config.panel.groupOrder.size(),
          L"one system ListView expands all groups in configured order with real icon snapshots");
    auto groupTitle = [](int index) {
        wchar_t text[128] = {};
        LVGROUP group     = {};
        group.cbSize      = sizeof(group);
        group.mask        = LVGF_HEADER;
        group.pszHeader   = text;
        group.cchHeader   = ARRAYSIZE(text);
        if (ListView_GetGroupInfo(app.panel.list, index, &group) == -1 || !group.pszHeader)
            return std::wstring{};
        return std::wstring(group.pszHeader);
    };
    check(groupTitle(0) == L"效率工具 (5)" && groupTitle(1) == L"影音娱乐 (3)" && groupTitle(2) == L"连接服务 (4)",
          L"native group titles count only the icons displayed in each group");
    auto first = app.panel.TileRect(0), fourth = app.panel.TileRect(3), fifth = app.panel.TileRect(4);
    check(first.top == fourth.top && fifth.top > first.top, L"system icon layout has four columns and wraps the fifth icon");
    check(!(GetWindowLongW(app.panel.list, GWL_STYLE) & WS_VSCROLL) && (GetWindowLongW(app.panel.list, GWL_STYLE) & LVS_NOLABELWRAP),
          L"short panel fits without a vertical scrollbar and uses single-line names");
    TrayItem longName;
    longName.process = L"AnApplicationWithAVeryLongNameAndNoSpaces.exe";
    int  cellWidth   = fourth.left - app.panel.TileRect(2).left;
    auto caption     = app.panel.Caption(longName, cellWidth, true);
    check(!caption.empty() && ListView_GetStringWidth(app.panel.list, caption.c_str()) < cellWidth,
          L"long executable names fit within their own icon column");
    SaveTestWindow(app.panel.window, app.tray.root + L"\\native-panel-preview.bmp");
    SaveTestWindow(app.panel.window, app.tray.root + L"\\native-panel-" + std::to_wstring(GetDpiForWindow(app.panel.window)) + L".bmp");
    DWORD gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int repeat = 0; repeat < 15; ++repeat)
        RedrawWindow(app.panel.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    check(gdi == GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), L"repainting system controls does not leak GDI objects");
    check(std::none_of(app.tray.icons.begin(), app.tray.icons.end(), [](const TrayItem& icon) { return icon.image; }) &&
              std::none_of(app.panel.icons.begin(), app.panel.icons.end(), [](const TrayItem& icon) { return icon.image; }),
          L"panel releases scan icons after copying pixels into the image list");
    auto snapshot = app.tray.icons;
    app.tray.icons.clear();
    LVITEMW firstImage        = {};
    firstImage.mask           = LVIF_IMAGE;
    wchar_t         text[128] = {};
    NMLVGETINFOTIPW tip       = {};
    tip.hdr.hwndFrom          = app.panel.list;
    tip.hdr.code              = LVN_GETINFOTIPW;
    tip.pszText               = text;
    tip.cchTextMax            = ARRAYSIZE(text);
    SendMessageW(app.panel.window, WM_NOTIFY, 0, (LPARAM)&tip);
    check(app.panel.icons.size() == 12 && snapshot.front().tip == text && ImageList_GetImageCount(app.panel.images) == 12 &&
              ListView_GetItem(app.panel.list, &firstImage) && firstImage.iImage == 0,
          L"panel retains images and tooltip text after clearing background scan results");
    app.panel.Close();
    for (int n = 0; n < 100; ++n) {
        app.tray.icons.push_back(snapshot[n % 12]);
        app.tray.icons.back().image = CopyIcon(app.icon);
    }
    app.OpenTrayPanel(anchor);
    RECT before, footer;
    GetWindowRect(app.panel.window, &before);
    GetWindowRect(GetDlgItem(app.panel.window, IDC_CAPTURE_NOW), &footer);
    SendMessageW(app.panel.list, WM_KEYDOWN, VK_END, 0);
    ListView_EnsureVisible(app.panel.list, 99, FALSE);
    auto last = app.panel.TileRect(99);
    RECT client;
    GetClientRect(app.panel.list, &client);
    MapWindowPoints(app.panel.list, app.panel.window, (POINT*)&client, 2);
    report += L"Panel DPI=" + std::to_wstring(GetDpiForWindow(app.panel.window)) + L" list=" + std::to_wstring(client.top) + L".." + std::to_wstring(client.bottom) + L" last=" +
              std::to_wstring(last.top) + L".." + std::to_wstring(last.bottom) + L"\n";
    check(last.top >= client.top && last.bottom <= client.bottom, L"system scrolling reaches the final icon without covering fixed footer controls");
    SendMessageW(app.panel.list, WM_VSCROLL, SB_BOTTOM, 0);
    last = app.panel.TileRect(99);
    check(last.top >= client.top && last.bottom <= client.bottom, L"scrolling to the end keeps the last selection clear of the footer");
    SendMessageW(app.panel.list, WM_KEYDOWN, VK_HOME, 0);
    RECT title = {};
    check(ListView_GetGroupRect(app.panel.list, 0, LVGGR_HEADER, &title) && title.top >= 0 && app.panel.TileRect(0).bottom <= client.bottom,
          L"Home scrolls the first group title and first icon into view");
    ListView_SetItemState(app.panel.list, 99, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    RECT after, footerAfter;
    GetWindowRect(app.panel.window, &after);
    GetWindowRect(GetDlgItem(app.panel.window, IDC_CAPTURE_NOW), &footerAfter);
    check(EqualRect(&before, &after) && EqualRect(&footer, &footerAfter), L"native scrolling leaves popup position and footer unchanged");
    auto memory = NativeResources::Read();
    report += L"PanelOpenPrivateWorkingSetBytes=" + std::to_wstring(memory.privateWorking) + L"\n";
    check(memory.privateWorking < 7 * 1048576, L"open panel private working set stays below 7 MiB");
    SendMessageW(GetDlgItem(app.panel.window, IDC_CAPTURE_NOW), WM_KEYDOWN, VK_ESCAPE, 0);
    check(!app.panel.window && !app.panel.list && !app.panel.images && app.panel.icons.empty(),
          L"Escape from footer releases the panel, image list and snapshots");
    app.tray.rules.config.panel.width = 340;
    app.OpenTrayPanel(anchor);
    RECT previousControl = {}, bounds = {};
    GetWindowRect(app.panel.window, &bounds);
    bool fits = GetWindowRect(GetDlgItem(app.panel.window, CaptureStatusControl), &previousControl);
    for (int id : {int(IDC_CAPTURE_NOW), int(IDC_CAPTURE_SETTINGS), IDC_RESTORE_ALL}) {
        RECT control = {};
        fits &= GetWindowRect(GetDlgItem(app.panel.window, id), &control) && control.left > previousControl.right && control.right < bounds.right &&
                control.top < previousControl.bottom && control.bottom < bounds.bottom;
        previousControl = control;
    }
    check(fits, L"status and all actions fit on one row at minimum panel width");
    app.panel.Close();
    app.tray.icons.resize(6);
    for (auto& icon : app.tray.icons) {
        icon.group = L"隐藏";
        icon.image = CopyIcon(app.icon);
    }
    app.tray.rules.config.panel.columns     = 6;
    app.tray.rules.config.panel.iconSize    = 44;
    app.tray.rules.config.panel.showNames   = false;
    app.tray.rules.config.panel.showCapture = false;
    app.OpenTrayPanel(anchor);
    check(!GetDlgItem(app.panel.window, IDC_CAPTURE_NOW), L"capture footer can be disabled");
    RECT area = {};
    GetClientRect(app.panel.list, &area);
    RECT left = {}, right = {};
    check(ListView_GetItemRect(app.panel.list, 0, &left, LVIR_ICON) && ListView_GetItemRect(app.panel.list, 5, &right, LVIR_ICON) &&
              left.top == right.top && left.left >= 0 && right.right <= area.right && right.bottom <= area.bottom &&
              !(GetWindowLongW(app.panel.list, GWL_STYLE) & (WS_VSCROLL | WS_HSCROLL)),
          L"six large icons fit on a single row in a narrow panel without names or footer");
    SaveTestWindow(app.panel.window, app.tray.root + L"\\native-panel-narrow.bmp");
    app.panel.Close();
    app.tray.icons.clear();
    app.tray.rules.config   = previous;
    app.tray.rules.bindings = previousState;
    return ok;
}
