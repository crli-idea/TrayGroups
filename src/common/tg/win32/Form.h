#pragma once
#include "../Form.h"
#include "Folder.h"
#include <array>
#include <commctrl.h>
#include <string_view>

namespace tg::win32 {
// 所有控件由父窗口持有。辅助控件的 ID 由调用方分配，避免和现有资源冲突。
template <class T, size_t N, class Field = ui::Field<T>> struct Form {
    using Control = ui::Control;
    std::span<const Field> fields;
    std::array<int, N>     ids, auxiliary{};
    bool                   Create(HWND page, int top, bool (*enabled)(HWND, std::wstring_view) = nullptr) const {
        if (fields.size() > N)
            return false;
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
            int h = r.bottom - r.top;
            if (!wcscmp(kind, L"COMBOBOX"))
                h *= 6;
            HWND child = CreateWindowExW(!wcscmp(kind, L"EDIT") ? WS_EX_CLIENTEDGE : 0, kind, title, WS_VISIBLE | WS_CHILD | style, r.left, r.top,
                                         r.right - r.left, h, page, (HMENU)(INT_PTR)id, nullptr, nullptr);
            if (child)
                SendMessageW(child, WM_SETFONT, SendMessageW(page, WM_GETFONT, 0, 0), FALSE);
            return child;
        };
        auto visible = [&](size_t i) {
            auto feature = fields[i].view.requiresFeature;
            return !*feature || (enabled && enabled(page, feature));
        };
        auto              height = [&](size_t i) { return fields[i].Flag() ? 17 : 22; };
        std::wstring_view group;
        for (size_t i = 0; i < fields.size(); ++i) {
            if (!visible(i))
                continue;
            auto&             field = fields[i];
            auto&             view  = field.view;
            std::wstring_view label(field.label);
            if (group != view.group) {
                if (!group.empty())
                    top += 5;
                group = view.group;
                if (!group.empty()) {
                    int size = 16;
                    for (size_t j = i; j < fields.size() && group == fields[j].view.group; ++j)
                        if (visible(j))
                            size += height(j);
                    if (!add(L"BUTTON", view.group, BS_GROUPBOX, -1, 7, top, 330, size))
                        return false;
                    top += 14;
                }
            }
            int y = top;
            top += height(i);
            if (field.Flag()) {
                if (!add(L"BUTTON", label.data(), WS_TABSTOP | BS_AUTOCHECKBOX, ids[i], 17, y, 0, 13))
                    return false;
                continue;
            }
            if (!add(L"STATIC", label.data(), SS_NOPREFIX, -1, 17, y + 3, 62, 12))
                return false;
            bool  presets = view.control == Control::Presets;
            bool  folder  = view.control == Control::Folder;
            bool  slider  = view.control == Control::Slider;
            int   width   = folder ? 194 : presets ? 156 : field.Text() ? (!field.Hint().empty() ? 90 : 0) : 42;
            DWORD style   = presets ? CBS_DROPDOWN | CBS_AUTOHSCROLL : ES_AUTOHSCROLL | (field.Text() ? 0 : ES_NUMBER);
            auto  input   = add(presets ? L"COMBOBOX" : L"EDIT", L"", WS_TABSTOP | style, ids[i], 82, y, width, 16);
            if (!input)
                return false;
            if (field.limit)
                SendMessageW(input, presets ? CB_LIMITTEXT : EM_SETLIMITTEXT, field.limit, 0);
            for (auto text : view.presets)
                SendMessageW(input, CB_ADDSTRING, 0, (LPARAM)text);
            if (folder) {
                if (!auxiliary[i] || !add(L"BUTTON", L"浏览…", BS_PUSHBUTTON | WS_TABSTOP, auxiliary[i], 281, y, 46, 16))
                    return false;
                continue;
            }
            if (slider) {
                INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
                InitCommonControlsEx(&controls);
                auto track = add(TRACKBAR_CLASSW, L"", TBS_NOTICKS | WS_TABSTOP, auxiliary[i], 129, y, 109, 17);
                if (!auxiliary[i] || !track)
                    return false;
                SendMessageW(track, TBM_SETRANGEMIN, FALSE, field.range.min);
                SendMessageW(track, TBM_SETRANGEMAX, TRUE, field.range.max);
            }
            auto hint = field.Hint();
            if (!hint.empty() && !add(L"STATIC", hint.c_str(), SS_NOPREFIX, -1, slider ? 243 : 89 + width, y + 3, 0, 12))
                return false;
        }
        return true;
    }
    void Load(HWND page, const T& model) const {
        for (size_t i = 0; i < fields.size(); ++i) {
            auto value = fields[i].Get(model);
            if (fields[i].Flag())
                CheckDlgButton(page, ids[i], value == L"true" ? BST_CHECKED : BST_UNCHECKED);
            else
                SetDlgItemTextW(page, ids[i], value.c_str());
            if (fields[i].view.control == Control::Slider)
                SendDlgItemMessageW(page, auxiliary[i], TBM_SETPOS, TRUE, std::wcstol(value.c_str(), nullptr, 10));
        }
    }

    // 输入框是最终值，滑块只提供快捷调整；手输越界时须保留原文供校验。
    bool Scroll(HWND page, HWND track) const {
        for (size_t i = 0; i < fields.size(); ++i) {
            if (fields[i].view.control != Control::Slider || !track || GetDlgItem(page, auxiliary[i]) != track)
                continue;
            auto pos   = (UINT)SendMessageW(track, TBM_GETPOS, 0, 0);
            BOOL valid = FALSE;
            if (GetDlgItemInt(page, ids[i], &valid, FALSE) != pos || !valid)
                SetDlgItemInt(page, ids[i], pos, FALSE);
            return true;
        }
        return false;
    }
    bool Changed(HWND page, WPARAM w) const {
        for (size_t i = 0; i < fields.size(); ++i) {
            if (ids[i] != LOWORD(w))
                continue;
            auto code = HIWORD(w);
            if (fields[i].view.control == Control::Presets)
                return code == CBN_SELCHANGE || code == CBN_EDITCHANGE;
            if (fields[i].Flag())
                return code == BN_CLICKED;
            if (code != EN_CHANGE)
                return false;
            if (fields[i].view.control == Control::Slider) {
                BOOL valid = FALSE;
                auto value = GetDlgItemInt(page, ids[i], &valid, FALSE);
                if (valid)
                    SendDlgItemMessageW(page, auxiliary[i], TBM_SETPOS, TRUE, value);
            }
            return true;
        }
        return false;
    }
    static std::wstring Text(HWND input) {
        std::wstring s(GetWindowTextLengthW(input) + 1, L'\0');
        s.resize(GetWindowTextW(input, s.data(), (int)s.size()));
        s.erase(s.find_last_not_of(L" \t") + 1);
        s.erase(0, s.find_first_not_of(L" \t"));
        return s;
    }
    bool Browse(HWND page, WPARAM w, HINSTANCE instance, int resource) const {
        for (size_t i = 0; i < fields.size(); ++i) {
            if (fields[i].view.control != Control::Folder || w != (WPARAM)auxiliary[i])
                continue;
            auto         edit = GetDlgItem(page, ids[i]);
            auto         path = Text(edit);
            FolderPicker picker{path, {}};
            auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(resource), GetAncestor(page, GA_ROOT), FolderPicker::Proc, (LPARAM)&picker);
            if (result == IDOK && IsWindow(edit) && path != Text(edit))
                SetWindowTextW(edit, path.c_str());
            else if (result == -1)
                MessageBeep(MB_ICONWARNING);
            return true;
        }
        return false;
    }
    // 未创建的条件字段保留原值。整页通过后才修改草稿。
    int Read(HWND page, T& model, std::wstring& error) const {
        T draft = model;
        for (size_t i = 0; i < fields.size(); ++i) {
            HWND  input = GetDlgItem(page, ids[i]);
            auto& field = fields[i];
            if (!input && *field.view.requiresFeature)
                continue;
            auto text = field.Flag() ? (IsDlgButtonChecked(page, ids[i]) == BST_CHECKED ? L"true" : L"false") : Text(input);
            if (!input || !field.Set(draft, text)) {
                error = std::wstring(field.label) + (field.Text() ? L"：请检查内容和长度" : L"：请输入 " + field.Hint());
                return ids[i];
            }
        }
        model = std::move(draft);
        return 0;
    }
};
template <class T, size_t N> Form(const ui::Field<T> (&)[N], std::array<int, N>, std::array<int, N> = {}) -> Form<T, N>;
} // namespace tg::win32