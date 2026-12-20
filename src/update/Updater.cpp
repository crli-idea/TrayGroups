#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <memory>
#include "../app/AppVersion.h"
#include "Install.h"

namespace Update {
constexpr wchar_t Title[] = L"TrayGroups 更新";
struct Download {
    std::wstring path, error;
    size_t limit;
    Bytes bytes;
    Handle worker;
    bool done = false;
};
using Job = std::shared_ptr<Download>;
static DWORD WINAPI Receive(void *arg) {
    std::unique_ptr<Job> owner(static_cast<Job *>(arg));
    auto &job = **owner;
    if (!Fetch(job.path, job.limit, job.bytes, job.error) && job.error.empty())
        job.error = L"无法连接 GitHub 或下载中断，请检查网络后重试。错误码 " +
                    std::to_wstring(GetLastError());
    return 0;
}
static HRESULT CALLBACK Progress(HWND dialog, UINT msg, WPARAM, LPARAM, LONG_PTR context) {
    auto &job = *reinterpret_cast<Download *>(context);
    if (msg == TDN_CREATED) {
        SendMessageW(dialog, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 40);
        SetForegroundWindow(dialog);
    } else if (msg == TDN_TIMER && !job.done &&
               WaitForSingleObject(job.worker, 0) == WAIT_OBJECT_0) {
        job.done = true;
        SendMessageW(dialog, TDM_CLICK_BUTTON, IDCANCEL, 0);
    }
    return S_OK;
}
// 取消只关闭本次更新器。网络线程不持有主程序状态，也不向磁盘写入半份程序。
static bool DownloadFile(const std::wstring &path, size_t limit, const wchar_t *label, Bytes &bytes,
                         std::wstring &error) {
    auto job = std::make_shared<Download>();
    job->path = path;
    job->limit = limit;
    auto arg = new Job(job);
    job->worker = CreateThread(nullptr, 0, Receive, arg, 0, nullptr);
    if (!job->worker) {
        delete arg;
        error = L"无法启动下载线程。";
        return false;
    }
    TASKDIALOGCONFIG config{sizeof(config)};
    config.dwFlags =
        TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = Title;
    config.pszMainInstruction = label;
    config.pszContent = L"GitHub · crli-idea/TrayGroups";
    config.pfCallback = Progress;
    config.lpCallbackData = (LONG_PTR)job.get();
    if (FAILED(TaskDialogIndirect(&config, nullptr, nullptr, nullptr)))
        error = L"无法显示更新进度。";
    if (!job->done)
        return false;
    bytes = std::move(job->bytes);
    error = job->error;
    return error.empty();
}
static int Report(const std::wstring &error) {
    if (error.empty())
        return 0;
    MessageBoxW(nullptr, error.c_str(), Title, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return 1;
}
static int Run(const std::wstring &args) {
    Version current{};
    if (!ParseVersion(TRAYGROUPS_VERSION_TEXT, current))
        return 2;
    bool cli = args == L"--check" || args == L"--verify";
    auto self = TraySupport::ExePath();
    auto data = self.substr(0, self.find_last_of(L'\\'));
    auto target = data.substr(0, data.find_last_of(L'\\')) + L"\\TrayGroups.exe";
    HWND host = FindWindowW(HostClass, nullptr);
    Handle parent;
    if (!cli) {
        DWORD pid = 0;
        GetWindowThreadProcessId(host, &pid);
        if (!pid || args != std::to_wstring(pid) || TraySupport::FileName(data) != L"data")
            return 2;
        parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        wchar_t path[32768];
        DWORD length = 32768;
        if (!parent || !QueryFullProcessImageNameW(parent, 0, path, &length) ||
            _wcsicmp(path, target.c_str()) || !MatchesVersion(target, current))
            return Report(L"请在原程序目录运行 TrayGroups.exe 后重新检查更新。");
    }
    Bytes bytes;
    std::wstring error;
    auto get = [&](const std::wstring &path, size_t limit, const wchar_t *label) {
        return cli ? Fetch(path, limit, bytes, error)
                   : DownloadFile(path, limit, label, bytes, error);
    };
    Release release;
    if (!get(Latest, 1024, L"正在检查更新…"))
        return cli ? 3 : Report(error);
    if (!ParseManifest(bytes, release))
        return cli ? 4 : Report(L"版本清单无效，请稍后重试。");
    if (cli) {
        if (args == L"--verify" &&
            (!get(Asset(release), 16 * 1024 * 1024, L"") || Sha256(bytes) != release.hash))
            return 5;
        auto result = std::string("{\"current\":\"v" TRAYGROUPS_VERSION_TEXT "\",\"latest\":\"") +
                      release.tag +
                      "\",\"available\":" + (release.version > current ? "true" : "false") +
                      "}\r\n";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result.data(), (DWORD)result.size(), &written,
                  nullptr);
        return 0;
    }
    if (release.version <= current) {
        MessageBoxW(nullptr, L"当前版本 v" TRAYGROUPS_VERSION_W L"，没有可用更新。", Title,
                    MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return 0;
    }
    auto version = TraySupport::Wide(release.tag);
    auto prompt = L"当前版本 v" TRAYGROUPS_VERSION_W L"\n新版本 " + version +
                  L"\n\n仅更新 TrayGroups.exe，保留分组、截图和壁纸。\n安装完成后会自动重启 "
                  L"TrayGroups。\n\n现在下载并安装吗？";
    if (MessageBoxW(nullptr, prompt.c_str(), Title,
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION | MB_SETFOREGROUND) != IDYES)
        return 0;
    if (!get(Asset(release), 16 * 1024 * 1024, L"正在下载 TrayGroups…") ||
        !Apply(host, parent, target, data, bytes, release, error))
        return Report(error);
    MessageBoxW(nullptr, (L"已更新至 " + version + L"，TrayGroups 已重新运行。").c_str(), Title,
                MB_ICONINFORMATION | MB_SETFOREGROUND);
    return 0;
}
} // namespace Update
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    return Update::Run(args);
}
