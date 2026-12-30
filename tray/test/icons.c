// Isolated receiver, deliberately not linked to the plugin or any SDK.
#define UNICODE
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>

static NOTIFYICONDATAW icons[3];
static LRESULT CALLBACK receive(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg >= WM_APP + 80 && msg < WM_APP + 83) {
        printf("%u %u %u\n", msg - WM_APP - 80, LOWORD(l), msg == WM_APP + 81 ? HIWORD(l) : (UINT)w);
        fflush(stdout);
        return 0;
    }
    if (msg == WM_APP + 9) {
        NOTIFYICONDATAW extra = icons[0];
        extra.uID = 74;
        wcscpy(extra.szTip, L"New fixture icon");
        return Shell_NotifyIconW(w ? NIM_ADD : NIM_DELETE, &extra);
    }
    if (msg == WM_APP + 10) {
        NOTIFYICONDATAW updated = icons[1];
        updated.uFlags = NIF_GUID | NIF_TIP;
        wcscpy(updated.szTip, L"Updated fixture tip");
        return Shell_NotifyIconW(NIM_MODIFY, &updated);
    }
    if (msg == WM_DESTROY) {
        for (int i = 0; i < 3; ++i)
            Shell_NotifyIconW(NIM_DELETE, &icons[i]);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

int main(void) {
    WNDCLASSW cls = {.lpfnWndProc = receive, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"TrayGroups.Fixture"};
    if (!RegisterClassW(&cls))
        return 1;
    HWND h = CreateWindowW(cls.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, cls.hInstance, NULL);
    for (int i = 0; i < 3; ++i) {
        NOTIFYICONDATAW *n = &icons[i];
        n->cbSize = sizeof *n;
        n->hWnd = h;
        n->uID = 71 + i;
        n->uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_STATE;
        n->hIcon = LoadIconW(NULL, IDI_APPLICATION);
        n->uCallbackMessage = WM_APP + 80 + i;
        n->dwStateMask = NIS_HIDDEN;
        n->dwState = i == 2 ? NIS_HIDDEN : 0;
        swprintf(n->szTip, 128, L"Tray fixture %d", i);
        if (i == 1) {
            n->uFlags |= NIF_GUID;
            if (FAILED(CoCreateGuid(&n->guidItem)))
                return 2;
        }
        if (!Shell_NotifyIconW(NIM_ADD, n))
            return 3;
        if (i == 1) {
            n->uVersion = NOTIFYICON_VERSION_4;
            if (!Shell_NotifyIconW(NIM_SETVERSION, n))
                return 4;
        }
    }
    printf("ready %llu\n", (unsigned long long)(UINT_PTR)h);
    fflush(stdout);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
        DispatchMessageW(&msg);
    return 0;
}
