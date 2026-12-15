#pragma once

// 用固定数量的图标触发纵向滚动。锁屏或没有 Explorer 时也能检查真实控件和排版。
static bool CheckLayoutSample(std::wstring &report) {
    std::vector<TrayItem> sample;
    for (UINT n = 1; n <= 24; ++n) {
        TrayItem icon;
        icon.owner = mainWindow;
        icon.id = n;
        icon.runtime = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), mainWindow, n};
        icon.callback = ActCallback;
        icon.process = L"Sample" + Number(n) + L".exe";
        icon.path = L"C:\\Sample\\" + icon.process;
        icon.tip = n == 1 ? L"长名称示例 — Editor with a long title and a recently opened file"
                          : L"示例程序 " + Number(n);
        icon.image = CopyIcon(LoadIconW(nullptr, n % 2 ? IDI_INFORMATION : IDI_APPLICATION));
        icon.addressKnown = n % 3 != 0;
        if (n <= 14) {
            icon.state = TBSTATE_HIDDEN;
            settingsDraft.programAssignments[Lower(icon.process)] = n <= 8 ? L"工具" : L"隐藏";
        }
        sample.push_back(std::move(icon));
    }
    FillSettings(sample);
    bool ok = ListView_GetItemCount(listWindow) == 24 &&
              ControlText(GetDlgItem(settingsPages[0], IDC_UI_SUBTITLE)).find(L"T 面板 14") !=
                  std::wstring::npos;
    settingsMatcher.ResolveGroups(sample);
    items = std::move(sample);
    OpenTrayPanel();
    ok &= popupList && ListView_GetItemCount(popupList) == 14 && popupIcons.size() == 14;
    for (size_t i = 0; i < popupIcons.size(); ++i)
        ok &= popupIcons[i].id == i + 1;
    ClosePopup();
    FreeItems(items);
    report += ok ? L"PASS: sample list shows 24 icons, T contains exactly the 14 grouped icons\n"
                 : L"FAIL: settings summary or T panel disagrees with sample membership\n";
    return ok;
}

static bool SettingsLayoutRegression(std::wstring &report) {
    bool passed = true;
    auto check = [&](bool value, const std::wstring &label) {
        report += (value ? L"PASS: " : L"FAIL: ") + label + L"\n";
        passed &= value;
    };
    check(TabCtrl_GetRowCount(settingsTabs) == 1, L"all six settings tabs fit on a single row");
    int visibleRows = ListView_GetCountPerPage(listWindow);
    report += L"SettingsVisibleRows=" + Number(visibleRows) + L"\n";
    check(visibleRows >= 11, L"compact settings list shows at least 11 complete rows");
    RECT listBounds = {};
    GetClientRect(listWindow, &listBounds);
    int columnWidth = 0;
    for (int column = 0; column < 3; ++column)
        columnWidth += ListView_GetColumnWidth(listWindow, column);
    check(Header_GetItemCount(ListView_GetHeader(listWindow)) == 3 &&
              columnWidth <= listBounds.right,
          L"icon, group and visibility fit without horizontal scrolling");
    for (int page = 0; page < SettingsPageCount; ++page) {
        SelectSettingsPage(page);
        RedrawWindow(settingsWindow, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        auto name = Number(GetDpiForWindow(settingsWindow)) + L"-page-" + Number(page);
        bool fits = SaveTestWindow(settingsWindow, baseDir + L"\\settings-" + name + L".bmp");
        HWND current = settingsPages[page];
        RECT client;
        GetClientRect(current, &client);
        std::vector<RECT> controls;
        for (HWND child = GetWindow(current, GW_CHILD); child;
             child = GetWindow(child, GW_HWNDNEXT)) {
            RECT bounds;
            GetWindowRect(child, &bounds);
            MapWindowPoints(nullptr, current, (POINT *)&bounds, 2);
            fits &= bounds.left >= 0 && bounds.top >= 0 && bounds.right <= client.right &&
                    bounds.bottom <= client.bottom;
            if (ClassOf(child) == L"Button" &&
                (GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX)
                continue;
            RECT overlap;
            for (const auto &previous : controls)
                fits &= !IntersectRect(&overlap, &previous, &bounds);
            controls.push_back(bounds);
        }
        check(fits, L"settings controls fit without overlap at " + name);
    }
    SelectSettingsPage(0);
    return passed;
}
