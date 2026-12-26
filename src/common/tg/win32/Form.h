#pragma once
#include "../Form.h"
#include <array>
#include <windows.h>

namespace tg::win32 {
// 布局用对话框单位，继承属性页字体和 Tab 顺序。所有控件由父窗口持有。
template <class T, size_t N> struct Form {
    const ui::Field<T> (&fields)[N];
    std::array<int, N> ids;
    bool               Create(HWND page, int top) const {
        RECT area{};
        GetClientRect(page, &area);
        auto add = [&](const wchar_t* kind, const wchar_t* title, DWORD style, int id, int x, int y, int width, int height) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(page, &r);
            if (!width) {
                RECT margin{0, 0, 14, 0};
                MapDialogRect(page, &margin);
                r.right = area.right - margin.right;
            }
            if (r.right > area.right || r.bottom > area.bottom || r.right <= r.left)
                return HWND{};
            HWND h = CreateWindowExW(!wcscmp(kind, L"EDIT") ? WS_EX_CLIENTEDGE : 0, kind, title, WS_VISIBLE | WS_CHILD | style, r.left, r.top,
                                     r.right - r.left, r.bottom - r.top, page, (HMENU)(INT_PTR)id, nullptr, nullptr);
            if (h)
                SendMessageW(h, WM_SETFONT, SendMessageW(page, WM_GETFONT, 0, 0), FALSE);
            return h;
        };
        for (size_t i = 0; i < N; ++i) {
            auto& field = fields[i];
            if (field.Flag()) {
                if (!add(L"BUTTON", field.label, WS_TABSTOP | BS_AUTOCHECKBOX, ids[i], 14, top, 0, 13))
                    return false;
                top += 21;
                continue;
            }
            bool wide = field.Text() && !*field.hint;
            if (!add(L"STATIC", field.label, SS_NOPREFIX, -1, 14, top + (wide ? 0 : 3), 64, 12))
                return false;
            if (wide)
                top += 14;
            DWORD style = WS_TABSTOP | ES_AUTOHSCROLL | (field.Text() ? 0 : ES_NUMBER);
            int   width = wide ? 0 : field.Text() ? 76 : 50;
            auto  input = add(L"EDIT", L"", style, ids[i], wide ? 14 : 82, top, width, 16);
            if (!input)
                return false;
            if (field.limit)
                SendMessageW(input, EM_SETLIMITTEXT, field.limit, 0);
            if (!wide && !add(L"STATIC", field.Hint().c_str(), SS_NOPREFIX, -1, 92 + width, top + 3, 0, 12))
                return false;
            top += 27;
        }
        return true;
    }
    void Load(HWND page, const T& model) const {
        for (size_t i = 0; i < N; ++i) {
            auto value = fields[i].Get(model);
            if (fields[i].Flag())
                CheckDlgButton(page, ids[i], value == L"true" ? BST_CHECKED : BST_UNCHECKED);
            else
                SetDlgItemTextW(page, ids[i], value.c_str());
        }
    }
    // 整页通过后才修改草稿。隐藏字段（如已停用插件的选项）保留原值。
    int Read(HWND page, T& model, std::wstring& error) const {
        T draft = model;
        for (size_t i = 0; i < N; ++i) {
            HWND input = GetDlgItem(page, ids[i]);
            if (input && !(GetWindowLongW(input, GWL_STYLE) & WS_VISIBLE))
                continue;
            std::wstring text;
            auto&        field = fields[i];
            if (field.Flag())
                text = IsDlgButtonChecked(page, ids[i]) == BST_CHECKED ? L"true" : L"false";
            else {
                text.resize(GetWindowTextLengthW(input) + 1);
                text.resize(GetWindowTextW(input, text.data(), (int)text.size()));
                text.erase(text.find_last_not_of(L" \t") + 1);
                text.erase(0, text.find_first_not_of(L" \t"));
            }
            if (!input || !field.Set(draft, text)) {
                error = std::wstring(field.label) + (field.Text() ? L"：请检查内容和长度" : L"：请输入 " + field.Hint());
                return ids[i];
            }
        }
        model = std::move(draft);
        return 0;
    }
};
} // namespace tg::win32
