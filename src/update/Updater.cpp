#include "../common/Win32.h"

#include "../common/AppPaths.h"
#include "../common/AppVersion.h"
#include "Install.h"
#include "Migration.h"
#include <memory>

namespace Update {
constexpr wchar_t Title[] = L"TrayGroups 更新";
struct Download {
    std::wstring path;
    size_t       limit;
    std::wstring error;
    Bytes        bytes;
    Handle       worker{};
    bool         done = false;
};
using Job = std::shared_ptr<Download>;
static DWORD WINAPI Receive(void* arg) {
    std::unique_ptr<Job> owner(static_cast<Job*>(arg));
    auto&                job = **owner;
    if (!Fetch(job.path, job.limit, job.bytes, job.error) && job.error.empty())
        job.error = L"无法连接 GitHub 或下载中断，请检查网络后重试。错误码 " + std::to_wstring(GetLastError());
    return 0;
}
static HRESULT CALLBACK Progress(HWND dialog, UINT msg, WPARAM, LPARAM, LONG_PTR context) {
    auto& job = *reinterpret_cast<Download*>(context);
    if (msg == TDN_CREATED) {
        SendMessageW(dialog, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 40);
        SetForegroundWindow(dialog);
    } else if (msg == TDN_TIMER && !job.done && WaitForSingleObject(job.worker, 0) == WAIT_OBJECT_0) {
        job.done = true;
        SendMessageW(dialog, TDM_CLICK_BUTTON, IDCANCEL, 0);
    }
    return S_OK;
}
// 取消只关闭本次更新器。网络线程不持有主程序状态，也不向磁盘写入半份程序。
static bool DownloadFile(const std::wstring& path, size_t limit, const wchar_t* label, Bytes& bytes, std::wstring& error) {
    auto job    = std::make_shared<Download>(path, limit);
    auto arg    = new Job(job);
    job->worker = CreateThread(nullptr, 0, Receive, arg, 0, nullptr);
    if (!job->worker) {
        delete arg;
        return TraySupport::Fail(error, L"无法启动下载线程。");
    }
    TASKDIALOGCONFIG config{sizeof(config)};
    config.dwFlags            = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
    config.dwCommonButtons    = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle     = Title;
    config.pszMainInstruction = label;
    config.pszContent         = L"GitHub · crli-idea/TrayGroups";
    config.pfCallback         = Progress;
    config.lpCallbackData     = (LONG_PTR)job.get();
    if (FAILED(TaskDialogIndirect(&config, nullptr, nullptr, nullptr)))
        return TraySupport::Fail(error, L"无法显示更新进度。");
    if (!job->done)
        return false;
    bytes = std::move(job->bytes);
    error = job->error;
    return error.empty();
}
static int Report(const std::wstring& error) {
    if (error.empty())
        return 0;
    MessageBoxW(nullptr, error.c_str(), Title, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return 1;
}
static int Run(const std::wstring& args) {
    const bool            check      = args == L"--check" || args == L"--verify";
    const bool            install    = args == L"--install";
    const bool            cli        = check || install;
    const bool            standalone = args.empty() || install;
    auto                  self       = TraySupport::ExePath();
    auto                  root       = self.substr(0, self.find_last_of(L'\\'));
    auto                  target     = root + L"\\TrayGroups.exe";
    auto                  data       = AppPaths::Data(root);
    HWND                  host       = FindWindowW(HostClass, nullptr);
    Handle                parent;
    NativeHandles::Handle lock;
    if (!check) {
        lock = CreateMutexW(nullptr, FALSE, L"Local\\TrayGroups.Update.Install");
        if (!lock || GetLastError() == ERROR_ALREADY_EXISTS)
            return cli ? 1 : Report(L"另一个更新器正在运行。");
        Bundle::Transaction previous(root);
        if (previous.Pending() && (!standalone || host || !previous.Recover()))
            return cli ? 1 : Report(L"发现未完成的升级，请先退出程序并重新运行 update.exe；备份位于 data\\backup。");
    }
    Version          current{};
    VS_FIXEDFILEINFO info{};
    if (Bundle::VersionInfo(target, info))
        current = {HIWORD(info.dwFileVersionMS), LOWORD(info.dwFileVersionMS), HIWORD(info.dwFileVersionLS)};
    else if (!check || !ParseVersion(TRAYGROUPS_VERSION_TEXT, current))
        return cli ? 2 : Report(L"请把 update.exe 放到旧版 TrayGroups.exe 所在目录。");
    if (standalone && host)
        return cli ? 1 : Report(L"请先正常退出 TrayGroups，等待图标恢复，再运行 update.exe。");
    if (!standalone && !check) {
        DWORD pid = TraySupport::WindowPid(host);
        if (!pid || args != std::to_wstring(pid))
            return 2;
        parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!parent || _wcsicmp(TraySupport::ProcessPath(parent).c_str(), target.c_str()))
            return Report(L"请在原程序目录运行 TrayGroups.exe 后重新检查更新。");
    }
    auto         currentText = std::to_string(current[0]) + "." + std::to_string(current[1]) + "." + std::to_string(current[2]);
    Bytes        bytes;
    std::wstring error;
    auto         get = [&](const std::wstring& path, size_t limit, const wchar_t* label) {
        return cli ? Fetch(path, limit, bytes, error) : DownloadFile(path, limit, label, bytes, error);
    };
    Release release;
    if (!get(Latest, 1024, L"正在检查更新…"))
        return cli ? 3 : Report(error);
    if (!ParseManifest(bytes, release) || release.version < Version{3, 1, 0})
        return cli ? 4 : Report(L"版本清单无效，请稍后重试。");
    if (check) {
        if (args == L"--verify") {
            if (!get(Asset(release), 16 * 1024 * 1024, L""))
                return 5;
            if (Sha256(bytes) != release.hash)
                return 6;
        }
        auto result = std::string("{\"current\":\"v" + currentText + "\",\"latest\":\"") + release.tag +
                      "\",\"available\":" + (release.version > current ? "true" : "false") + "}\r\n";
        TraySupport::WriteAll(GetStdHandle(STD_OUTPUT_HANDLE), result.data(), (DWORD)result.size());
        return 0;
    }
    if (release.version <= current) {
        if (install)
            return 1;
        MessageBoxW(nullptr, (L"当前版本 v" + TraySupport::Wide(currentText) + L"，没有可用更新。").c_str(), Title,
                    MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return 0;
    }
    auto version = TraySupport::Wide(release.tag);
    auto prompt  = L"当前版本 v" + TraySupport::Wide(currentText) + L"\n新版本 " + version +
                   L"\n\n更新主程序和发行清单中的项目插件，保留个人配置、数据和其他扩展。\n安装完成后会自动重启 "
                   L"TrayGroups。\n\n现在下载并安装吗？";
    if (!install && MessageBoxW(nullptr, prompt.c_str(), Title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION | MB_SETFOREGROUND) != IDYES)
        return 0;
    if (!get(Asset(release), 16 * 1024 * 1024, L"正在从 GitHub 下载 TrayGroups…"))
        return cli ? 5 : Report(error);
    if (!AppPaths::EnsureData(root))
        return cli ? 1 : Report(L"无法写入程序目录。");
    bool ok;
    if (standalone) {
        Config::Transaction tx(Config::Path(root));
        ok = !FindWindowW(HostClass, nullptr) && Migration::Prepare(root, tx, error) &&
             Apply(nullptr, nullptr, target, data, bytes, release, error, [&](const auto& path) { return tx.Commit(error) && Launch(path); });
    } else
        ok = Apply(host, parent, target, data, bytes, release, error);
    if (ok && current < Version{3, 1, 0})
        Migration::ArchiveFlatModules(root);
    if (!ok)
        return cli ? 1 : Report(error.empty() ? L"更新未能完成，请确认程序已退出。" : error);
    if (cli)
        return 0;
    MessageBoxW(nullptr, (L"已更新至 " + version + L"，TrayGroups 已重新运行。").c_str(), Title, MB_ICONINFORMATION | MB_SETFOREGROUND);
    return 0;
}
} // namespace Update
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    return Update::Run(TraySupport::Trim(args));
}
