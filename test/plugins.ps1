$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'
$root = Join-Path $build ('plugins-test\' + [guid]::NewGuid().ToString('N'))
$exe = Join-Path $root 'TrayGroups.exe'
$ini = Join-Path $root 'groups.ini'
$dir = Join-Path $root 'plugins'
$commands = [ordered]@{TrayIcon=3200; Groups=3100; Resources=3101; Capture=3102; Wallpaper=3103; Sshfs=3104; Update=3105}
if (!('TrayGroupsDllTest' -as [type])) {
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class TrayGroupsDllTest {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, IntPtr name);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr window, string name);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr window,uint message,IntPtr w,IntPtr l,uint flags,uint timeout,out IntPtr result);
}
"@
}
function Find-HostWindow { [TrayGroupsDllTest]::FindWindow('Crli.TrayGroups.Native',[IntPtr]::Zero) }
function Send-HostCommand([int]$command, [int]$message=273) {
    [uint32]$processId = 0
    [void][TrayGroupsDllTest]::GetWindowThreadProcessId($window,[ref]$processId)
    if ($processId -ne $app.Id) { throw 'Test window owner changed' }
    $result = [IntPtr]::Zero
    if (![TrayGroupsDllTest]::SendMessageTimeout($window,$message,[IntPtr]$command,[IntPtr]::Zero,2,5000,[ref]$result)) {
        throw "Production command $command timed out"
    }
}
function Check-Module([string]$name,[bool]$expected) {
    $app.Refresh()
    if ($app.HasExited) { throw "Host exited with code $($app.ExitCode) during $name" }
    $loaded = @($app.Modules | Where-Object FileName -eq (Join-Path $dir "$name.dll")).Count
    if ($loaded -ne [int]$expected) { throw "$name loaded=$loaded expected=$expected" }
}
function Start-Fixture {
    if ((Find-HostWindow) -ne [IntPtr]::Zero) { throw 'Close the resident TrayGroups before testing production plugins' }
    $script:app = Start-Process -FilePath $exe -ArgumentList '--background' -WindowStyle Hidden -PassThru
    $until = [DateTime]::UtcNow.AddSeconds(8)
    do {
        Start-Sleep -Milliseconds 200
        $script:window = Find-HostWindow
    } while ($window -eq [IntPtr]::Zero -and !$app.HasExited -and [DateTime]::UtcNow -lt $until)
    if ($window -eq [IntPtr]::Zero) {throw 'Production fixture failed to start'}
    Send-HostCommand 0 0
}
function Stop-Fixture {
    if ($app -and !$app.HasExited -and $window -ne [IntPtr]::Zero) {
        Send-HostCommand 0 0x8003
        if (!$app.WaitForExit(8000) -or $app.ExitCode) { throw 'Plugin shutdown failed' }
    }
}
New-Item -ItemType Directory -Path $root -Force | Out-Null
Copy-Item (Join-Path $build 'TrayGroups.exe') $exe
$fixture = & "$PSScriptRoot\..\build-plugin.ps1" -Source "$PSScriptRoot\PluginFixture.cpp" -OutputDirectory $root
@"
[Settings]
FoldOriginalIcons=0
DebugLogging=1
[SSHFS]
Enabled=1
Drive=Q:
Remote=\\sshfs.k\fixture@unmapped.invalid
[Capture]
IntervalMinutes=1440
"@ | Set-Content -LiteralPath $ini -Encoding UTF8
try {
    Start-Fixture
    foreach ($name in $commands.Keys) { Check-Module $name $true }
    Send-HostCommand 103
    Send-HostCommand 1
    foreach ($name in $commands.Keys) {
        Send-HostCommand $commands[$name]
        Check-Module $name $false
        $dll = Join-Path $dir "$name.dll"
        Copy-Item -LiteralPath (Join-Path $build "plugins\$name.dll") -Destination $dll -Force
        "PASS unload and replace $name.dll"
    }
    Stop-Fixture
    Start-Fixture
    foreach ($name in $commands.Keys) { Check-Module $name $false }
    'PASS all seven disabled settings persist across restart'
    Send-HostCommand 1
    foreach ($name in $commands.Keys) {
        Send-HostCommand $commands[$name]
        Check-Module $name $true
        Send-HostCommand $commands[$name]
        Check-Module $name $false
        Send-HostCommand $commands[$name]
        Check-Module $name $true
        "PASS hot reload $name.dll in PID $($app.Id)"
    }
    Copy-Item -LiteralPath $fixture -Destination $dir
    Send-HostCommand 0 0x8004
    Check-Module PluginFixture $false
    Send-HostCommand 3201
    Check-Module PluginFixture $true
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.PluginFixture') -ne $window) { throw 'Start hook missing' }
    Send-HostCommand 3201
    Check-Module PluginFixture $false
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.PluginFixture') -ne [IntPtr]::Zero) { throw 'Stop hook missing' }
    'PASS dynamically discovered an independently built DLL and ran its start and stop hooks'
    Send-HostCommand 2103
    Send-HostCommand 10
    'PASS host and settings remain accessible with T off and after switching plugins'
} finally {
    Stop-Fixture
}
