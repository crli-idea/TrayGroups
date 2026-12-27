#pragma once
#include "NativeHandles.h"
#include <algorithm>
#include <string>
#include <windows.h>

// 模板中的 ID 依次对应路径、列表、上一级、转到和提示。仅枚举本地盘一层，
// 不让断开的 SSHFS/网络驱动器阻塞常驻窗口。网络路径可在原表单直接输入。
namespace tg::win32 {
struct FolderPicker {
    enum { Path = 10, Items, Up, Go, Status };
    std::wstring&       result;
    std::wstring        current;
    static std::wstring Input(HWND page) {
        auto         edit = GetDlgItem(page, Path);
        std::wstring path(GetWindowTextLengthW(edit) + 1, L'\0');
        path.resize(GetWindowTextW(edit, path.data(), (int)path.size()));
        return path;
    }
    void Open(HWND page, std::wstring path) {
        auto list    = GetDlgItem(page, Items);
        auto message = [&](const wchar_t* s) { SetDlgItemTextW(page, Status, s); };
        if (!path.empty()) {
            for (auto& c : path)
                if (c == L'/')
                    c = L'\\';
            wchar_t full[32768];
            auto    n = GetFullPathNameW(path.c_str(), std::size(full), full, nullptr);
            if (!n || n >= std::size(full) || path.size() < 3 || path[1] != L':' || path[2] != L'\\' ||
                GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) {
                message(L"请选择本地目录，网络路径可在表单中直接填写。");
                return;
            }
            path = full;
            while (path.size() > 3 && path.back() == L'\\')
                path.pop_back();
            auto attr = GetFileAttributesW(path.c_str());
            if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                message(L"找不到此目录，请检查路径。");
                return;
            }
        }
        current = path;
        SetDlgItemTextW(page, Path, path.c_str());
        EnableWindow(GetDlgItem(page, Up), !path.empty());
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        auto add = [&](const wchar_t* name) { SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)name); };
        message(path.empty() ? L"双击本地磁盘进入目录。" : L"双击进入子目录，或选择当前目录。");
        if (path.empty()) {
            DWORD drives = GetLogicalDrives();
            for (wchar_t name[] = L"A:\\"; name[0] <= L'Z'; ++name[0])
                if ((drives & (1u << (name[0] - L'A'))) && GetDriveTypeW(name) == DRIVE_FIXED)
                    add(name);
        } else {
            WIN32_FIND_DATAW                         data{};
            NativeHandles::Unique<HANDLE, FindClose> scan(FindFirstFileW((path + (path.back() == L'\\' ? L"*" : L"\\*")).c_str(), &data));
            if (scan) {
                int  count    = 0;
                auto deadline = GetTickCount64() + 100;
                do {
                    if (GetTickCount64() >= deadline) {
                        message(L"目录较大，仅显示部分结果，可在上方输入完整路径。");
                        break;
                    }
                    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L".."))
                        continue;
                    if (++count > 1000) {
                        message(L"仅显示前 1000 个目录，可在上方输入完整路径。");
                        break;
                    }
                    add(data.cFileName);
                } while (FindNextFileW(scan, &data));
            }
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }
    static INT_PTR CALLBACK Proc(HWND page, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(page, DWLP_USER, l);
            auto& picker = *(FolderPicker*)l;
            picker.Open(page, {});
            if (!picker.result.empty())
                picker.Open(page, picker.result);
            return TRUE;
        }
        if (msg != WM_COMMAND)
            return FALSE;
        auto& self = *(FolderPicker*)GetWindowLongPtrW(page, DWLP_USER);
        auto  path = self.current;
        switch (w) {
        case IDCANCEL:
            EndDialog(page, IDCANCEL);
            break;
        case IDOK:
            if (!path.empty() && path == Input(page)) {
                self.result = path;
                EndDialog(page, IDOK);
                break;
            }
            [[fallthrough]];
        case Go:
            self.Open(page, Input(page));
            break;
        case Up:
            self.Open(page, path.size() <= 3 ? L"" : path.substr(0, (std::max)(size_t(3), path.find_last_of(L'\\'))));
            break;
        case MAKEWPARAM(Items, LBN_DBLCLK): {
            auto    list  = GetDlgItem(page, Items);
            auto    index = SendMessageW(list, LB_GETCURSEL, 0, 0);
            wchar_t name[MAX_PATH]{};
            if (index != LB_ERR && SendMessageW(list, LB_GETTEXT, index, (LPARAM)name) != LB_ERR)
                self.Open(page, path + (!path.empty() && path.back() != L'\\' ? L"\\" : L"") + name);
            break;
        }
        default:
            return FALSE;
        }
        return TRUE;
    }
};
} // namespace tg::win32