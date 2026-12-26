#include "Case.h"
#include <TraySupport.h>
using namespace TraySupport;
START {
    return true;
}
STOP {}
#ifdef FORM
static void AddFields(HWND h) {
    auto add = [&](const wchar_t* kind, const wchar_t* text, DWORD style, int id, int x, int y, int w, int height) {
        RECT r{x, y, x + w, y + height};
        MapDialogRect(h, &r);
        HWND control = CreateWindowExW(id ? WS_EX_CLIENTEDGE : 0, kind, text, WS_CHILD | WS_VISIBLE | style, r.left, r.top, r.right - r.left,
                                       r.bottom - r.top, h, (HMENU)(INT_PTR)id, nullptr, nullptr);
        SendMessageW(control, WM_SETFONT, SendMessageW(h, WM_GETFONT, 0, 0), TRUE);
    };
    for (int i = 0; i < (int)std::size(fields); ++i) {
        add(L"STATIC", fields[i].label, 0, 0, 12, 15 + i * 30, 80, 12);
        add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | (fields[i].max ? ES_NUMBER : 0), 10 + i, 98, 12 + i * 30, 146, 16);
    }
}
#endif
static INT_PTR CALLBACK Page(HWND h, UINT msg, WPARAM w, LPARAM l) {
    auto t    = reinterpret_cast<Trial*>(GetWindowLongPtrW(h, DWLP_USER));
    auto read = [&](int id) { return Utf8(WindowText(GetDlgItem(h, id))); };
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, l);
        t = reinterpret_cast<Trial*>(l);
#ifdef FORM
        AddFields(h);
#endif
        int id = 10;
        for (auto text : {t->values.interval, t->values.folder, t->values.format})
            SetDlgItemTextW(h, id++, Wide(text).c_str());
        if (t->action)
            SetTimer(h, 1, 500, nullptr);
        SetFocus(GetDlgItem(h, 10));
        return false;
    }
    if (msg == WM_TIMER && w == 1) {
        KillTimer(h, 1);
        t->opened();
        t->initialized = t->Initial(read(10).c_str(), read(11).c_str(), read(12).c_str());
        SetDlgItemTextW(h, 10, t->action == 1 ? L"25" : L"50");
        SetDlgItemTextW(h, 11, L"D:\\测试");
        SetDlgItemTextW(h, 12, L"HH-mm-ss");
        SendDlgItemMessageW(h, t->action == 1 ? IDOK : IDCANCEL, BM_CLICK, 0, 0);
        return true;
    }
    if (msg != WM_COMMAND || (LOWORD(w) != IDOK && LOWORD(w) != IDCANCEL))
        return false;
    if (LOWORD(w) == IDOK && !t->Save(read(10).c_str(), read(11).c_str(), read(12).c_str()))
        SetDlgItemTextW(h, 20, L"检查截图间隔（1–1440）、目录和文件名格式");
    else
        EndDialog(h, LOWORD(w));
    return true;
}
SHOW {
    DialogBoxParamW(GetModuleHandleW(L"sample.dll"), MAKEINTRESOURCEW(101), nullptr, Page, (LPARAM)t);
}
