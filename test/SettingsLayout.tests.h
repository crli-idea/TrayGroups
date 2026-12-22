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
            app.sheet.draft.config.programAssignments[Lower(icon.process)] = n <= 8 ? L"工具" : L"隐藏";
        }
        sample.push_back(std::move(icon));
    }
    FillSettings(sample);
    bool ok = ListView_GetItemCount(app.sheet.list) == 24 &&
              ControlText(GetDlgItem(app.sheet.pages[0], IDC_UI_SUBTITLE)).find(L"T 面板 14") != std::wstring::npos;
    app.sheet.draft.ResolveGroups(sample);
    app.icons = std::move(sample);
    OpenTrayPanel();
    ok &= app.panel.list && ListView_GetItemCount(app.panel.list) == 14 && app.panel.icons.size() == 14;
    for (size_t i = 0; i < app.panel.icons.size(); ++i)
        ok &= app.panel.icons[i].id == i + 1;
    app.panel.Close();
    app.icons.clear();
    report += ok ? L"PASS: sample list shows 24 icons, T contains exactly the 14 grouped icons\n"
                 : L"FAIL: settings summary or T panel disagrees with sample membership\n";
    return ok;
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
        SelectSettingsPage(page);
        RedrawWindow(app.sheet.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        auto name    = std::to_wstring(GetDpiForWindow(app.sheet.window)) + L"-page-" + std::to_wstring(page);
        bool fits    = SaveTestWindow(app.sheet.window, app.root + L"\\settings-" + name + L".bmp");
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
    SelectSettingsPage(0);
    return passed;
}
