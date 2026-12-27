#include "../src/common/Win32.h"

#include "../src/app/SshfsWatch.h"
#include "../src/common/DebugLog.h"
#include "../src/update/Migration.h"
#include "../src/config/Profile.h"
#include <cassert>
#include <cstdio>

using namespace TraySupport;

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--ok")
        return 0;
    auto         path = ExePath();
    auto         root = path.substr(0, path.find_last_of(L'\\'));
    Config::Node profile;
    Config::Read(Config::Path(root), profile);
    auto& config = profile.Plugin(L"sshfs");
    auto  parse  = [](const std::wstring& text) { return SshfsSelection::Parse(Migration::Import(text).Plugin(L"sshfs")); };
    if (argc == 2 && std::wstring(argv[1]) == L"--discover") {
        auto selection = parse(L"[Plugins]\nSSHFS=1");
        for (std::wstring drive = L"A:"; drive.front() <= L'Z'; ++drive.front()) {
            auto remote = SshfsSelection::Saved(drive);
            if (remote.empty())
                continue;
            auto    target = selection.Resolve(drive, remote);
            wchar_t device[2048]{};
            bool    active = QueryDosDeviceW(drive.c_str(), device, std::size(device)) && target.Matches(device);
            wprintf(L"%ls %ls\n", drive.c_str(), active ? L"eligible" : L"skipped");
        }
        return 0;
    }
    if (argc == 3) {
        std::wstring cmd = argv[1];
        if (cmd == L"--sshfs-probe") {
            auto stall = root + L"\\stall";
            for (int i = 0; i < 600 && GetFileAttributesW(stall.c_str()) != INVALID_FILE_ATTRIBUTES; ++i)
                Sleep(50);
        }
        return SshfsWatch::Helper(cmd + L" " + argv[2], config);
    }
    auto window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    assert(window);
    if (argc == 2 && std::wstring(argv[1]) == L"--fixture") {
        DebugLog::Initialize(root);
        SshfsWatch watch;
        watch.Configure(window, config);
        if (!watch.Active())
            return 1;
        for (int i = 0; i < 600 && GetFileAttributesW((root + L"\\stop").c_str()) == INVALID_FILE_ATTRIBUTES; ++i) {
            watch.Scan();
            Sleep(100);
        }
        watch.Stop();
        return 0;
    }
    const std::wstring configText = L"[SSHFS]\nEnabled=1\nDrive=r:\nRemote=";
    const std::wstring remote     = L"\\\\sshfs.k\\user@host";
    auto               fixed      = [&](const std::wstring& text) { return parse(text).fixed; };
    auto               target     = fixed(configText + remote);
    assert(target.drive == L"R:" && target.login == L"user@host" && target.port == L"22");
    assert(fixed(configText + remote + L"\n[Plugins]\nSSHFS=0").drive.empty());
    assert(fixed(L"[Plugins]\nSSHFS=1\n[SSHFS]\nEnabled=0\nDrive=r:\nRemote=" + remote).drive == L"R:");
    auto custom = fixed(configText + remote + L"!2222");
    assert(custom.port == L"2222" && custom.login == target.login);
    assert(target.Matches(L"\\Device\\Volume{123}\\sshfs.k\\user@host"));
    assert(!target.Matches(L"\\Device\\Volume{123}\\sshfs.k\\user@other"));
    assert(!target.Matches(L"\\Device\\HarddiskVolume1"));
    assert(!target.Matches(L"\\Device\\Volume{123}\\sshfs\\user@host"));
    assert(fixed(L"[HangWatch]\nEnabled=1\nForceRestart=1").drive.empty());
    assert(fixed(L"[SSHFS]\nEnabled=0\nDrive=R:\nRemote=" + remote).drive.empty());
    for (auto invalid : {L"\\\\sshfs\\user@host", L"\\\\sshfs.k\\user@host\\folder", L"\\\\sshfs.k\\-option@host", L"\\\\sshfs.k\\user@host!65536",
                         L"\\\\sshfs.k\\a@b!0", L"\\\\sshfs.k\\user@host -o", L"\\\\sshfs.k\\user@a@b", L"\\\\other\\user@host"})
        assert(fixed(configText + invalid).drive.empty());
    const auto automatic = parse(L"[Plugins]\nSSHFS=1\n[SSHFS]\nDrive=\nRemote=\n");
    assert(automatic.automatic);
    auto first  = automatic.Resolve(L"H:", remote);
    auto second = automatic.Resolve(L"Z:", L"\\\\sshfs.kr\\other@machine!2222");
    assert(first.drive == L"H:" && second.drive == L"Z:" && second.port == L"2222" && second.login == L"other@machine");
    assert(!first.Matches(L"\\Device\\Volume{123}\\sshfs.k\\user@other"));
    for (auto other : {L"", L"\\\\server\\share", L"\\\\web@SSL\\DavWWWRoot", L"\\\\sshfs\\user@host", L"\\\\sshfs.k\\-x@host"})
        assert(automatic.Resolve(L"R:", other).drive.empty());
    auto selected = parse(configText + remote);
    assert(!selected.automatic && selected.Resolve(L"R:", remote).drive == L"R:");
    assert(selected.Resolve(L"X:", remote).drive.empty() && selected.Resolve(L"R:", second.remote).drive.empty());
    assert(!parse(configText) && !parse(L"[SSHFS]\nEnabled=1\nRemote=" + remote));
    assert(!parse(L"[Plugins]\nSSHFS=0\n[SSHFS]\nEnabled=1"));
    puts("PASS auto selection, distinct drives and ports, pinned identity, partial config, non-SSHFS exclusion");
    ProbeWindow failed, other;
    assert(failed.Next(0, 100, false) == ProbeWindow::Probe);
    assert(failed.Next(100, 2599, true) == ProbeWindow::Wait);
    assert(failed.Next(100, 2600, true) == ProbeWindow::Probe);
    assert(failed.Next(2600, 5099, true) == ProbeWindow::Wait);
    assert(failed.Next(2600, 5100, true) == ProbeWindow::Verify);
    failed.Repaired(5100);
    assert(failed.Next(2600, 605099, false) == ProbeWindow::Cooldown);
    assert(failed.Next(2600, 605100, false) == ProbeWindow::Verify);
    failed.Repaired(605100);
    assert(failed.Next(2600, 3605099, false) == ProbeWindow::Cooldown);
    assert(other.Next(100, 120, false) == ProbeWindow::Probe);
    assert(other.Next(120, 160, false) == ProbeWindow::Wait);
    assert(other.Next(120, 5100, false) == ProbeWindow::Verify);
    DriveWatch delayed;
    delayed.timing = failed;
    delayed.Reset();
    assert(!delayed.timing.confirmAt && delayed.timing.nextRepair == 3605100);
    delayed.target           = target;
    delayed.volume           = L"\\Device\\Volume{123}\\sshfs.k\\user@host";
    delayed.timing.confirmAt = 5000;
    delayed.started          = 2500;
    delayed.probes[0]        = LaunchProcess(path, L"--ok", root, true);
    assert(delayed.probes[0] && WaitForSingleObject(delayed.probes[0], 5000) == WAIT_OBJECT_0);
    delayed.Tick(6000, delayed.volume, true);
    assert(delayed.healthy && !delayed.repair && !delayed.sftp && !delayed.timing.confirmAt);
    delayed.restorePending = true;
    delayed.Tick(9000, L"\\Device\\Volume{456}\\sshfs.k\\other@host", true);
    assert(!delayed.restorePending && !delayed.healthy && !delayed.repair);
    delayed.Tick(12000, L"", true);
    assert(!delayed.sftp && !delayed.repair);
    puts("PASS late successful probe, changed identity and manual disconnect cancel repair");
    puts("PASS independent outage windows, 4999/5000 ms, immediate errors, reset and repair throttling");
    SshfsWatch watch;
    watch.Configure(window, {});
    assert(!watch.Configured() && !watch.Active());
    watch.Configure(window, Migration::Import(configText + remote).Plugin(L"sshfs"));
    assert(watch.Configured() && watch.Active());
    watch.Configure(window, {});
    assert(!watch.Configured() && !watch.Active());
    DestroyWindow(window);
    puts("PASS key mapping, identity, invalid settings, legacy settings, start/reload/stop");
    return 0;
}
