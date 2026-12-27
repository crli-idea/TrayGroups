#include "../common/Win32.h"

#include "../common/AppPaths.h"
#include "../common/DebugLog.h"
#include "../update/UpdateProtocol.h"
#include "Application.h"

using namespace TraySupport;
namespace {
std::wstring Caption(DWORD pid) {
    return L"TrayGroups.Plugin." + std::to_wstring(pid);
}
} // namespace

// The child receives only this plugin's validated values. No configuration
// file or command line contains the transient settings payload.
bool Plugins::Module::Send(HWND owner, const std::wstring& action) {
    std::wstring payload = action;
    if (action.empty())
        for (auto& [key, value] : values.fields)
            payload += key + L"=" + *value.value + L"\n";
    COPYDATASTRUCT packet{action.empty() ? 1u : 2u, DWORD((payload.size() + 1) * sizeof(wchar_t)), payload.data()};
    DWORD_PTR      reply{};
    if (!Alive() || WindowPid(channel) != GetProcessId(process) ||
        !SendMessageTimeoutW(channel, WM_COPYDATA, (WPARAM)owner, (LPARAM)&packet, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &reply)) {
        DebugLog::Write(L"PLUGIN worker stopped or timed out " + spec.id);
        Unload(true);
        return false;
    }
    return reply != 0;
}
bool Plugins::Module::StartWorker(Application& app) {
    process = LaunchProcess(ExePath(), L"--extension " + spec.id, app.tray.root);
    if (!process)
        return false;
    parent        = app.window;
    auto caption  = Caption(GetProcessId(process));
    auto deadline = GetTickCount64() + 2000;
    do {
        channel = FindWindowExW(HWND_MESSAGE, nullptr, L"Static", caption.c_str());
        if (channel && WindowPid(channel) == GetProcessId(process))
            return Send(parent, {});
    } while (GetTickCount64() < deadline && WaitForSingleObject(process, 10) == WAIT_TIMEOUT);
    return false;
}
void Plugins::Module::StopWorker() {
    if (!process)
        return;
    if (Alive()) {
        if (WindowPid(channel) == GetProcessId(process))
            PostMessageW(channel, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(process, 1000) == WAIT_TIMEOUT) {
            TerminateProcess(process, ERROR_TIMEOUT);
            WaitForSingleObject(process, 1000);
        }
    }
    process.Reset();
    channel = parent = nullptr;
}

int Plugins::Worker(Application& app, const std::wstring& id) {
    if (!Bundle::Identifier(id))
        return 2;
    app.window = FindWindowW(Update::HostClass, nullptr);
    NativeHandles::Handle host(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, WindowPid(app.window)));
    if (!host || _wcsicmp(ProcessPath(host).c_str(), ExePath().c_str()))
        return 2;
    DebugLog::Initialize(AppPaths::Data(app.tray.root));
    Module item;
    if (!item.spec.Read(app.tray.root + L"\\plugins\\" + id, id))
        return 2;
    item.spec.isolated = false;
    app.icon           = CopyIcon((HICON)GetClassLongPtrW(app.window, GCLP_HICON));
    auto channel       = CreateWindowW(L"Static", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!channel)
        return 2;
    struct Receiver {
        Module&      item;
        Application& app;
    } receiver{item, app};
    SetWindowLongPtrW(channel, GWLP_USERDATA, (LONG_PTR)&receiver);
    WNDPROC proc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        auto& [item, app] = *(Receiver*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (msg == WM_CLOSE) {
            PostQuitMessage(0);
            return 0;
        }
        if (msg > Module::EventBase && msg <= Module::EventBase + TG_EVENT_RELOAD && item.extension && item.extension->notify)
            item.extension->notify(msg - Module::EventBase, w, l);
        if (msg != WM_COPYDATA)
            return DefWindowProcW(h, msg, w, l);
        auto p = (COPYDATASTRUCT*)l;
        if ((HWND)w != app.window || !p || !p->lpData || !p->cbData || p->cbData % 2 || p->cbData > 1024 * 1024)
            return FALSE;
        std::wstring data((wchar_t*)p->lpData, p->cbData / 2 - 1);
        if (p->dwData == 2)
            return item.extension && item.extension->invoke &&
                   std::ranges::find(item.spec.commands, data, &Extensions::Action::key) != item.spec.commands.end() &&
                   item.extension->invoke(data.c_str());
        if (p->dwData != 1)
            return FALSE;
        Config::Node values;
        if (!ReadPairs(data, L'=', [&](const auto& key, auto value) {
                if (values.fields.contains(key))
                    return false;
                values.Set(key, std::move(value));
                return true;
            }))
            return FALSE;
        bool running = item.Loaded();
        if (!item.Load(app, values).empty())
            return FALSE;
        if (running)
            item.Activate(app, values);
        return TRUE;
    };
    SetWindowLongPtrW(channel, GWLP_WNDPROC, (LONG_PTR)proc);
    SetWindowTextW(channel, Caption(GetCurrentProcessId()).c_str());
    HANDLE wait = host;
    MSG    msg{};
    while (MsgWaitForMultipleObjects(1, &wait, FALSE, item.Loaded() ? INFINITE : 5000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (msg.message == WM_QUIT)
            break;
    }
    item.Unload();
    DestroyWindow(channel);
    return 0;
}
