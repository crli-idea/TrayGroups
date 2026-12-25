$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$output = Join-Path $PSScriptRoot 'build\settings-shell'
$portable = Join-Path $output 'portable'
New-Item -ItemType Directory -Path $portable -Force | Out-Null
if (-not ('TrayGroupsSettingsShell' -as [type])) {
    Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class TrayGroupsSettingsShell {
    public delegate bool Callback(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Callback callback, IntPtr data);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr window, StringBuilder text, int size);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, IntPtr name);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    public static IntPtr Dialog(uint pid) {
        IntPtr result=IntPtr.Zero;
        EnumWindows((window, data) => {
            uint owner; GetWindowThreadProcessId(window, out owner);
            if(owner==pid) {
                var text=new StringBuilder(64); GetClassName(window,text,64);
                if(text.ToString()=="#32770") result=window;
            }
            return true;
        },IntPtr.Zero);
        return result;
    }
}
'@
}
$hostClass = 'Crli.TrayGroups.Native'
if ([TrayGroupsSettingsShell]::FindWindow($hostClass, [IntPtr]::Zero) -ne [IntPtr]::Zero) {
    throw 'Normally exit the resident TrayGroups before the production settings test.'
}
$binary = Join-Path $portable 'TrayGroups.exe'
$plugins = Join-Path $portable 'plugins'
New-Item -ItemType Directory -Path $plugins -Force | Out-Null
Copy-Item -Path "$PSScriptRoot\build\plugins\*.dll" -Destination $plugins -Force
Copy-Item -LiteralPath (Join-Path $projectRoot 'test\build\TrayGroups.exe') -Destination $binary -Force
(Get-Content (Join-Path $projectRoot 'defaults\groups.yml') -Encoding UTF8 -Raw).Replace('interval_minutes: 10','interval_minutes: 1440') | Set-Content -LiteralPath (Join-Path $portable 'groups.yml') -Encoding UTF8
$checks = [System.Collections.Generic.List[string]]::new()
$app = $null
try {
    $app = Start-Process -FilePath $binary -ArgumentList '--background' -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    do {
        Start-Sleep -Milliseconds 40
        $window = [TrayGroupsSettingsShell]::FindWindow($hostClass, [IntPtr]::Zero)
    } while ($window -eq [IntPtr]::Zero -and [DateTime]::UtcNow -lt $deadline)
    # Simulate Explorer's first v4 NIN_SELECT after hidden startup.
    if ($window -eq [IntPtr]::Zero -or ![TrayGroupsSettingsShell]::PostMessage($window, 0x8001, [IntPtr]1, [IntPtr]0x10400)) {
        throw 'Could not post the first T click.'
    }
    do {
        Start-Sleep -Milliseconds 40
        $popup = [TrayGroupsSettingsShell]::FindWindow('Crli.TrayGroups.Popup', [IntPtr]::Zero)
    } while (![TrayGroupsSettingsShell]::IsWindowVisible($popup) -and [DateTime]::UtcNow -lt $deadline)
    if (![TrayGroupsSettingsShell]::IsWindowVisible($popup)) { throw 'First T click did not show the panel.' }
    [void][TrayGroupsSettingsShell]::SendMessage($popup, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
    $checks.Add('PASS first T click displays the panel after hidden startup')
    foreach ($page in 0..5) {
        $opener = Start-Process -FilePath $binary -WindowStyle Hidden -PassThru
        if (-not $opener.WaitForExit(5000)) { throw 'Second-instance settings request timed out.' }
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            $dialog = [TrayGroupsSettingsShell]::Dialog($app.Id)
            if ($dialog -ne [IntPtr]::Zero) { break }
            Start-Sleep -Milliseconds 20
        } while ([DateTime]::UtcNow -lt $deadline)
        if ($dialog -eq [IntPtr]::Zero) { throw "Settings page $page did not open." }
        # PSM_SETCURSEL uses the real production PropertySheet and message loop.
        [void][TrayGroupsSettingsShell]::SendMessage($dialog, 1125, [IntPtr]$page, [IntPtr]::Zero)
        $tabs = [TrayGroupsSettingsShell]::SendMessage($dialog, 1140, [IntPtr]::Zero, [IntPtr]::Zero)
        $selected = [TrayGroupsSettingsShell]::SendMessage($tabs, 4875, [IntPtr]::Zero, [IntPtr]::Zero)
        if ($selected.ToInt32() -ne $page) { throw "Production page $page was not selected." }
        # The title-bar X sends WM_SYSCOMMAND / SC_CLOSE, rather than WM_CLOSE.
        [void][TrayGroupsSettingsShell]::SendMessage($dialog, 274, [IntPtr]61536, [IntPtr]::Zero)
        if ([TrayGroupsSettingsShell]::IsWindow($dialog)) { throw "Production title-bar X did not close page $page." }
        $app.Refresh()
        if ($app.HasExited) { throw 'Closing settings unexpectedly terminated the tray program.' }
        $checks.Add("PASS production Release EXE: X closes page $page and the tray process stays alive")
    }
} finally {
    if ($app -and -not $app.HasExited) {
        $stopper = Start-Process -FilePath $binary -ArgumentList '--stop' -WindowStyle Hidden -PassThru
        if (-not $stopper.WaitForExit(5000) -or -not $app.WaitForExit(15000)) {
            throw 'Production settings test did not exit normally; it was not force-terminated.'
        }
    }
    $checks | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $output 'report.txt')
}
$checks
