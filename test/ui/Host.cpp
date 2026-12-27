#define UI_HOST
#include "Case.h"
#include <NativeResources.h>
#include <commctrl.h>

static HWND Top() {
    HWND result = nullptr;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM p) -> BOOL {
            if (IsWindowVisible(h) && GetWindowTextLengthW(h)) {
                *reinterpret_cast<HWND*>(p) = h;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&result);
    return result;
}
static void Sample(const char* name) {
    auto s = NativeResources::Read();
    printf("%s %llu %llu %lu %lu\n", name, s.privateWorking, s.privateCommit, GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
           GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
}
static int  cycle;
static bool photo;
static void Opened() {
    Sample("open");
    auto h = Top();
    if (!h) {
        puts("no visible window");
        exit(10);
    }
    if (!photo || cycle != 1 || GetModuleHandleW(L"slint_cpp.dll"))
        return;
    RECT r{};
    GetClientRect(h, &r);
    HDC   dc = GetDC(h), mem = CreateCompatibleDC(dc);
    void* bits{};
    auto  bitmap = NativeHandles::Dib(dc, r.right, r.bottom, 32, &bits);
    auto  old    = SelectObject(mem, bitmap);
    if (bits && PrintWindow(h, mem, PW_CLIENTONLY)) {
        GdiFlush();
        FILE* f = fopen("client.bgra", "wb");
        fprintf(f, "%ld %ld\n", r.right, r.bottom);
        fwrite(bits, 4, r.right * r.bottom, f);
        fclose(f);
    }
    SelectObject(mem, old);
    DeleteObject(bitmap);
    DeleteDC(mem);
    ReleaseDC(h, dc);
}
int main(int argc, char** argv) {
    setbuf(stdout, nullptr);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    bool interactive = argc > 1 && !strcmp(argv[1], "preview");
    if (!interactive) {
        wchar_t name[64]{};
        swprintf_s(name, L"TrayGroupsBench-%lu", GetCurrentProcessId());
        auto desktop = CreateDesktopW(name, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop || !SetThreadDesktop(desktop))
            return 8;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof controls, ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&controls);
    HWND      host = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    TG_HostV3 context{sizeof context, TG_ABI_V3, host, LoadIconW(nullptr, IDI_APPLICATION), L"bench", WM_APP + 1, WM_APP + 2, [](LPCWSTR) {}};
    photo = argc > 1 && !strcmp(argv[1], "photo");
    bool keep = argc > 1 && !strcmp(argv[1], "keep");
    Values values;
    NativeResources::Read();
    Sample("base");
    for (cycle = 1; cycle <= (interactive || photo || keep ? 1 : 10); ++cycle) {
        HMODULE dll = LoadLibraryW(L"sample.dll");
        if (!dll) {
            printf("load error %lu\n", GetLastError());
            return 1;
        }
        auto query = (TG_QueryPlugin)GetProcAddress(dll, "TrayGroupsPluginV3");
        auto show  = (Show)GetProcAddress(dll, "ShowSettings");
        if (!query || !show)
            return 2;
        auto api = query();
        if (!api || api->abi != TG_ABI_V3 || !api->start(&context,nullptr,0))
            return 3;
        Sample("idle");
        for (int n = 1; n <= (keep ? 10 : 1); ++n) {
            Trial t{values, Opened, interactive ? 0 : (keep ? n : cycle) % 2 ? 1 : 2};
            show(&t);
            if (Top())
                return 4;
            Sample("closed");
            if (!interactive) {
                if (!t.initialized || t.saved != (t.action == 1))
                    return 5;
                if (!t.Initial("25", "D:\\测试", "HH-mm-ss"))
                    return 6;
            }
            values = t.values;
        }
        api->stop();
        if (!FreeLibrary(dll))
            return 7;
        auto until = GetTickCount64() + 1000;
        printf("deferred %d\n", GetModuleHandleW(L"sample.dll") != nullptr);
        while (GetModuleHandleW(L"sample.dll") && GetTickCount64() < until) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(10);
        }
        bool retained = GetModuleHandleW(L"sample.dll") != nullptr;
        printf("retained %d\n", retained);
        Sample("unloaded");
        printf("runtime %d\n", GetModuleHandleW(L"slint_cpp.dll") != nullptr);
        if (retained)
            return 7;
    }
    DestroyWindow(host);
    puts("PASS");
}
