#pragma once

// 用固定数量的图标触发纵向滚动。锁屏或没有 Explorer 时也能检查真实控件和排版。
static bool CheckLayoutSample(std::wstring& report) {
    std::vector<TrayItem> sample;
    for (UINT n = 1; n <= 24; ++n) {
        TrayItem icon;
        icon.owner        = app.window;
        icon.id           = n;
        icon.runtime      = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), app.window, n};
        icon.callback     = ActCallback;
        icon.process      = L"Sample" + std::to_wstring(n) + L".exe";
        icon.path         = L"C:\\Sample\\" + icon.process;
        icon.tip          = n == 1 ? L"长名称示例 — Editor with a long title and a recently opened file" : L"示例程序 " + std::to_wstring(n);
        icon.image        = CopyIcon(LoadIconW(nullptr, n % 2 ? IDI_INFORMATION : IDI_APPLICATION));
        icon.addressKnown = n % 3 != 0;
        if (n <= 14) {
            icon.state                                                     = TBSTATE_HIDDEN;
            app.sheet.edit.draft.config.programAssignments[Lower(icon.process)] = n <= 8 ? L"工具" : L"隐藏";
        }
        sample.push_back(std::move(icon));
    }
    app.sheet.Fill(sample);
    bool ok = ListView_GetItemCount(app.sheet.list) == 24 &&
              ControlText(GetDlgItem(app.sheet.pages[0], IDC_UI_SUBTITLE)).find(L"T 面板 14") != std::wstring::npos;
    // 样例未注册到 Explorer。失效的取消分组操作只能更新页内提示，不能污染下一行。
    auto page = app.sheet.pages[GroupsPage];
    auto status = GetDlgItem(page, IDC_UI_SUBTITLE);
    auto summary = ControlText(status);
    ListView_SetItemState(app.sheet.list, 0, LVIS_SELECTED, LVIS_SELECTED);
    SendDlgItemMessageW(page, IDC_UNGROUP, BM_CLICK, 0, 0);
    bool warned = ControlText(status).find(L"图标已变化") != std::wstring::npos && IsWindowEnabled(app.sheet.window);
    ListView_SetItemState(app.sheet.list, 0, 0, LVIS_SELECTED);
    ListView_SetItemState(app.sheet.list, 8, LVIS_SELECTED, LVIS_SELECTED);
    bool preserved = warned && ControlText(status) == summary && ControlText(app.sheet.group) == L"隐藏" && !app.sheet.HasChanges();
    report += preserved ? L"PASS: stale ungroup shows an inline warning and preserves the next selection\n"
                        : L"FAIL: stale ungroup warning or selection is incorrect\n";
    app.sheet.edit.draft.ResolveGroups(sample);
    app.tray.icons = std::move(sample);
    app.OpenTrayPanel();
    ok &= app.panel.list && ListView_GetItemCount(app.panel.list) == 14 && app.panel.icons.size() == 14;
    for (size_t i = 0; i < app.panel.icons.size(); ++i)
        ok &= app.panel.icons[i].id == i + 1;
    app.panel.Close();
    app.tray.icons.clear();
    report += ok ? L"PASS: sample list shows 24 icons, T contains exactly the 14 grouped icons\n"
                 : L"FAIL: settings summary or T panel disagrees with sample membership\n";
    return ok && preserved;
}

static bool SettingsLayoutRegression(std::wstring& report) {
    bool passed = true;
    auto check  = [&](bool value, const std::wstring& label) {
        report += (value ? L"PASS: " : L"FAIL: ") + label + L"\n";
        passed &= value;
    };
    check(TabCtrl_GetRowCount(PropSheet_GetTabControl(app.sheet.window)) == 1, L"all six settings tabs fit on a single row");
    int visibleRows = ListView_GetCountPerPage(app.sheet.list);
    report += L"SettingsVisibleRows=" + std::to_wstring(visibleRows) + L"\n";
    check(visibleRows >= 11, L"compact settings list shows at least 11 complete rows");
    RECT listBounds = {};
    GetClientRect(app.sheet.list, &listBounds);
    int columnWidth = 0;
    for (int column = 0; column < 3; ++column)
        columnWidth += ListView_GetColumnWidth(app.sheet.list, column);
    check(Header_GetItemCount(ListView_GetHeader(app.sheet.list)) == 3 && columnWidth <= listBounds.right,
          L"icon, group and visibility fit without horizontal scrolling");
    for (int page = 0; page < SettingsPageCount; ++page) {
        app.sheet.Select(page);
        RedrawWindow(app.sheet.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        auto name    = std::to_wstring(GetDpiForWindow(app.sheet.window)) + L"-page-" + std::to_wstring(page);
        bool fits    = SaveTestWindow(app.sheet.window, app.tray.root + L"\\settings-" + name + L".bmp");
        HWND current = app.sheet.pages[page];
        RECT client;
        GetClientRect(current, &client);
        std::vector<RECT> controls;
        for (HWND child = GetWindow(current, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            RECT bounds;
            GetWindowRect(child, &bounds);
            MapWindowPoints(nullptr, current, (POINT*)&bounds, 2);
            fits &= bounds.left >= 0 && bounds.top >= 0 && bounds.right <= client.right && bounds.bottom <= client.bottom;
            if (ClassOf(child) == L"Button" && (GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX)
                continue;
            RECT overlap;
            for (const auto& previous : controls)
                fits &= !IntersectRect(&overlap, &previous, &bounds);
            controls.push_back(bounds);
        }
        check(fits, L"settings controls fit without overlap at " + name);
    }
    app.sheet.Select(0);
    // A second property sheet must dispatch to its own draft even while both windows are alive.
    Application second;
    second.tray.root = app.tray.root;
    second.tray.profilePath = app.tray.root + L"\\second-window.yml";
    second.tray.rules.config.panel.width = 550;
    second.icon = app.icon;
    auto firstWindow = app.sheet.window;
    auto firstPage = app.sheet.pages[AppearancePage];
    auto firstWidth = GetDlgItemInt(firstPage, IDC_PANEL_WIDTH, nullptr, FALSE);
    second.ShowSettings(AppearancePage);
    auto otherPage = second.sheet.pages[AppearancePage];
    bool isolated = second.sheet.window && second.sheet.window != firstWindow && firstPage != otherPage &&
                    GetDlgItemInt(otherPage, IDC_PANEL_WIDTH, nullptr, FALSE) == 550;
    HWND capturePage = second.sheet.pages[CapturePage];
    auto tab = [&](HWND item) { return GetNextDlgTabItem(capturePage, item, FALSE); };
    auto interval = GetDlgItem(capturePage, IDC_CAPTURE_INTERVAL);
    auto directory = GetDlgItem(capturePage, IDC_CAPTURE_DIRECTORY);
    auto browse = GetDlgItem(capturePage, IDC_CAPTURE_BROWSE);
    auto format = GetDlgItem(capturePage, IDC_CAPTURE_FORMAT);
    check(tab(nullptr) == interval && tab(interval) == directory && tab(directory) == browse && tab(browse) == format &&
              tab(format) == GetDlgItem(capturePage, IDC_CAPTURE_NOW), L"generated fields and folder picker precede actions in keyboard order");
    auto oldPath = ControlText(directory);
    auto cancelTimer = SetTimer(nullptr, 0, 50, [](HWND, UINT, UINT_PTR id, DWORD) {
        if (HWND dialog = ButtonDialog(L"选择保存目录")) {
            KillTimer(nullptr, id);
            SendDlgItemMessageW(dialog, IDCANCEL, BM_CLICK, 0, 0);
        }
    });
    SendMessageW(browse, BM_CLICK, 0, 0);
    KillTimer(nullptr,cancelTimer);
    check(!second.sheet.HasChanges() && ControlText(directory) == oldPath, L"cancelled directory picker leaves a clean form");
    auto track = GetDlgItem(otherPage, IDC_WIDTH_SLIDER);
    auto size = GetDlgItem(otherPage, IDC_SIZE_SLIDER);
    bool sliders = track && size && SendMessageW(track, TBM_GETPOS, 0, 0) == 550;
    SetDlgItemInt(otherPage, IDC_PANEL_ICON_SIZE, 38, FALSE);
    SendMessageW(track, TBM_SETPOS, TRUE, 472);
    SendMessageW(otherPage, WM_HSCROLL, TB_THUMBTRACK, (LPARAM)track);
    check(sliders && SendMessageW(size, TBM_GETPOS, 0, 0) == 38 && GetDlgItemInt(otherPage, IDC_PANEL_WIDTH, nullptr, FALSE) == 472,
          L"slider and typed values synchronize in both directions");
    check(ComboBox_GetCount(format) == 4 && ComboBox_SetCurSel(format, 1) == 1 && ControlText(format) == L"HH-mm-ss",
          L"filename presets populate the editable combo box");
    SetWindowTextW(format, L"yyyyMMdd_HH-mm");
    check(ControlText(format) == L"yyyyMMdd_HH-mm", L"custom filename remains editable");
    auto before = ReadText(second.tray.profilePath);
    SetDlgItemInt(otherPage, IDC_PANEL_WIDTH, 463, FALSE);
    SetDlgItemInt(otherPage, IDC_PANEL_COLUMNS, 7, FALSE);
    SendDlgItemMessageW(second.sheet.window, IDC_APPLY, BM_CLICK, 0, 0);
    check(second.sheet.window && second.sheet.edit.draft.config.panel.width == 550 &&
              !ControlText(GetDlgItem(otherPage, IDC_FORM_ERROR)).empty() && ReadText(second.tray.profilePath) == before,
          L"out-of-range form input reports inline and discards the entire page patch");
    SetDlgItemInt(otherPage, IDC_PANEL_COLUMNS, 4, FALSE);
    check(ControlText(GetDlgItem(otherPage, IDC_FORM_ERROR)).empty(), L"editing the page clears its inline error");
    isolated &= IsWindowEnabled(GetDlgItem(second.sheet.window, IDC_APPLY)) && !IsWindowEnabled(GetDlgItem(firstWindow, IDC_APPLY));
    SendMessageW(second.sheet.window, WM_CLOSE, 0, 0);
    check(isolated && !second.sheet.window && second.tray.rules.config.panel.width == 550 && app.sheet.window == firstWindow &&
              app.sheet.pages[AppearancePage] == firstPage && GetDlgItemInt(firstPage, IDC_PANEL_WIDTH, nullptr, FALSE) == firstWidth,
          L"closing another host discards only its draft and leaves this settings window intact");
    return passed;
}
