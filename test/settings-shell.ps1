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
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr page, int id);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")] static extern IntPtr Read(IntPtr window,uint msg,IntPtr count,StringBuilder value);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")] public static extern IntPtr Write(IntPtr window,uint msg,IntPtr w,string value);
    public static string Value(IntPtr edit) {
        var text=new StringBuilder(260);
        Read(edit,13,(IntPtr)text.Capacity,text);
        return text.ToString();
    }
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
foreach ($package in (& "$PSScriptRoot\..\src\Packages.ps1")) {
    Copy-Item -LiteralPath "$PSScriptRoot\build\plugins\$($package.Id)" -Destination $plugins -Recurse -Force
}
Copy-Item -LiteralPath (Join-Path $projectRoot 'test\build\TrayGroups.exe') -Destination $binary -Force
(Get-Content (Join-Path $projectRoot 'defaults\groups.yml') -Encoding UTF8 -Raw).Replace('interval_minutes: 10','interval_minutes: 1440') | Set-Content -LiteralPath (Join-Path $portable 'groups.yml') -Encoding UTF8
$checks = [System.Collections.Generic.List[string]]::new()
function Test-Form([string]$command, [int]$expected=0) {
    $start = [Diagnostics.ProcessStartInfo]::new($binary, "--form $command")
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $proc = [Diagnostics.Process]::Start($start)
    $outText = $proc.StandardOutput.ReadToEndAsync()
    $errText = $proc.StandardError.ReadToEndAsync()
    if (!$proc.WaitForExit(6000) -or $proc.ExitCode -ne $expected) { throw "Unexpected result for $command : $($proc.ExitCode) $($errText.Result)" }
    if ($expected) { return ($errText.Result | ConvertFrom-Json) }
    return ($outText.Result | ConvertFrom-Json)
}
$profileFile = Join-Path $portable 'groups.yml'
$baseHash = (Get-FileHash $profileFile).Hash
foreach ($bad in 'capture set interval_minutes=0','capture set interval_minutes=12x','capture set interval_minutes=1 interval_minutes=2',
                 'panel set width=422 columns=9','panel set show_names=yes','capture set file_name_format=HH:mm','capture set output_directory=D:bad') {
    if (!(Test-Form $bad 2).error) { throw "No field error for $bad" }
}
if ((Get-FileHash $profileFile).Hash -ne $baseHash) { throw 'Invalid patch wrote configuration' }
if (!(Test-Form 'panel set width=451 show_names=false').saved -or (Test-Form 'panel show').width -ne 451) { throw 'Offline set failed' }
$checks.Add('PASS offline set, invalid batches and duplicate keys')
$app = $null
try {
    $app = Start-Process -FilePath $binary -ArgumentList '--background' -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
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
        if ($page -eq 2) {
            $current = [TrayGroupsSettingsShell]::SendMessage($dialog,1142,[IntPtr]::Zero,[IntPtr]::Zero)
            $edit = [TrayGroupsSettingsShell]::GetDlgItem($current,135)
            $prior = [TrayGroupsSettingsShell]::Value($edit)
            if ($prior -ne '1440') { throw "Missing interval before CLI: page=$current edit=$edit value=$prior" }
            $saved = Test-Form 'capture set interval_minutes=1439'
            $shown = [TrayGroupsSettingsShell]::Value($edit)
            if (!$saved.saved -or $shown -ne '1439') { throw "Live interval: expected 1439, got $shown, saved=$($saved.saved)" }
            if (!(Test-Form 'panel set width=460').saved -or (Test-Form 'panel show').width -ne 460) { throw 'Live appearance update failed' }
            $directory = [TrayGroupsSettingsShell]::GetDlgItem($current,133)
            [void][TrayGroupsSettingsShell]::Write($directory,12,[IntPtr]::Zero,'relative-test')
            [void][TrayGroupsSettingsShell]::SendMessage($dialog,1134,[IntPtr]::Zero,[IntPtr]::Zero)
            if ((Test-Form 'capture show').output_directory -ne 'relative-test' -or (Test-Path "$portable\relative-test")) {throw 'Relative directory did not round-trip'}
            if ([TrayGroupsSettingsShell]::Value([TrayGroupsSettingsShell]::GetDlgItem($current,160)) -notlike '*.png') {throw 'Missing filename preview'}
            $checks.Add('PASS relative capture folder committed by GUI, read from CLI without creating directory, filename preview')
            $savedHash = (Get-FileHash $profileFile).Hash
            [void][TrayGroupsSettingsShell]::Write($edit,12,[IntPtr]::Zero,'13')
            if ((Test-Form 'capture set interval_minutes=17' 3).error -ne 'busy' -or
                [TrayGroupsSettingsShell]::Value($edit) -ne '13' -or
                (Get-FileHash $profileFile).Hash -ne $savedHash) { throw 'CLI overwrote the unsaved form' }
            $checks.Add('PASS resident updates open controls, preserves dirty edits and refuses conflicting CLI writes')
        }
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
