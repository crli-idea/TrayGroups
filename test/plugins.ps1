$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'
$root = Join-Path $build ('plugins-test\' + [guid]::NewGuid().ToString('N'))
$exe = Join-Path $root 'TrayGroups.exe'
$ini = Join-Path $root 'groups.yml'
$dir = Join-Path $root 'plugins'
$commands = [ordered]@{}
foreach ($package in (& "$PSScriptRoot\..\src\Packages.ps1")) { $commands[$package.Name]=3100+$commands.Count }
if (!('TrayGroupsDllTest' -as [type])) {
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class TrayGroupsDllTest {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, IntPtr name);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern bool SetProp(IntPtr window, string name, IntPtr value);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr window, string name);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr hwnd, int id);
    [DllImport("user32.dll",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)]
    private static extern IntPtr ReadText(IntPtr window,uint message,IntPtr size,System.Text.StringBuilder text,uint flags,uint timeout,out IntPtr result);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window,uint msg,IntPtr w,IntPtr l);
    [DllImport("user32.dll", EntryPoint="SendMessageW",CharSet=CharSet.Unicode)] public static extern IntPtr Write(IntPtr window,uint msg,IntPtr w,string text);
    public static string Details(IntPtr window) {
        var text = new System.Text.StringBuilder(2048);
        IntPtr length;
        ReadText(GetDlgItem(window,122),13,(IntPtr)text.Capacity,text,2,1000,out length);
        return text.ToString();
    }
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
    $path=if ($commands.Contains($name)) { "$dir\$name\$name.dll" } else { "$dir\$name.dll" }
    $loaded = @($app.Modules | Where-Object FileName -eq $path).Count
    if (!$commands.Contains($name)) {
        if ($loaded) {throw "Extension leaked into the resident process: $name"}
        $loaded = @(Get-Process -Name TrayGroups -ErrorAction SilentlyContinue | Where-Object {$_.Id -ne $app.Id -and $_.Path -eq $exe} |
            ForEach-Object {$_.Modules} | Where-Object FileName -eq $path).Count
    }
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
    $until = [DateTime]::UtcNow.AddSeconds(18)
    while (![TrayGroupsDllTest]::GetProp($window,'TrayGroups.Ready').ToInt64()) {
        if ($app.HasExited -or [DateTime]::UtcNow -gt $until) {throw 'Host did not finish plugin startup'}
        Start-Sleep -Milliseconds 50
    }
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
New-Item -ItemType Directory -Path $dir -Force | Out-Null
foreach ($name in $commands.Keys) { Copy-Item -LiteralPath "$build\plugins\$name" -Destination $dir -Recurse }
$fixture = & "$PSScriptRoot\..\build-plugin.ps1" -Source "$PSScriptRoot\PluginFixture.cpp" -OutputDirectory $root
@"
host:
  debug_logging: true
plugins:
  groups:
    fold_original_icons: false
  sshfs:
    enabled: true
    drive: 'Q:'
    remote: '\\sshfs.k\fixture@unmapped.invalid'
  capture:
    interval_minutes: 1440 # preserve
"@ | Set-Content -LiteralPath $ini -Encoding UTF8
try {
    Start-Fixture
    foreach ($name in $commands.Keys) { Check-Module $name $true }
    # A partial mapping must unload only SSHFS. Correcting the YAML should bring it back.
    $profileText = Get-Content -LiteralPath $ini -Encoding UTF8 -Raw
    $profileText.Replace("drive: 'Q:'", "drive: ''") | Set-Content -LiteralPath $ini -Encoding UTF8
    Send-HostCommand 0 0x8004
    foreach ($name in $commands.Keys) { Check-Module $name ($name -ne 'Sshfs') }
    $profileText | Set-Content -LiteralPath $ini -Encoding UTF8
    Send-HostCommand 0 0x8004
    Check-Module Sshfs $true
    'PASS invalid configuration unloads just that module; corrected configuration restarts it'
    Send-HostCommand 103
    $resources = [TrayGroupsDllTest]::FindWindow('#32770','TrayGroups · 资源占用')
    [uint32]$ownerId = 0
    [void][TrayGroupsDllTest]::GetWindowThreadProcessId($resources,[ref]$ownerId)
    if ($ownerId -ne $app.Id) { throw 'Missing resource window' }
    foreach ($expected in @($false, $true)) {
        Send-HostCommand $commands.Capture
        Check-Module Capture $expected
        Check-Module Resources $true
        $until = [DateTime]::UtcNow.AddSeconds(4)
        do {
            Start-Sleep -Milliseconds 150
            $details = [TrayGroupsDllTest]::Details($resources)
            $matchesPeak = $details.Length -gt 0 -and ($details.Contains('最近截图采样峰值') -eq $expected)
        } until ($matchesPeak -or [DateTime]::UtcNow -gt $until)
        if (!$matchesPeak) { throw "Resource window failed to track Capture=$expected" }
    }
    'PASS live resource window survives Capture unload and reacquires the peak on reload'
    Send-HostCommand 1
    foreach ($name in $commands.Keys) {
        Send-HostCommand $commands[$name]
        Check-Module $name $false
        $dll = Join-Path $dir "$name\$name.dll"
        Copy-Item -LiteralPath (Join-Path $build "plugins\$name\$name.dll") -Destination $dll -Force
        "PASS unload and replace $name.dll"
    }
    Stop-Fixture
    Start-Fixture
    foreach ($name in $commands.Keys) { Check-Module $name $false }
    if (!(Get-Content -LiteralPath $ini -Encoding UTF8 -Raw).Contains('interval_minutes: 1440 # preserve')) {throw 'Plugin switch lost comment'}
    'PASS all seven disabled settings persist across restart'
    # A wrong DLL under a trusted filename must not run its start hook.
    $update = Join-Path $dir 'update\Update.dll'
    Copy-Item -LiteralPath $fixture -Destination $update -Force
    (Get-Content -LiteralPath $ini -Encoding UTF8 -Raw) -replace '(update:\s+enabled: )false','$1true'  | Set-Content -LiteralPath $ini -Encoding UTF8
    Send-HostCommand 0 0x8004
    Check-Module Update $false
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.PluginFixture') -ne [IntPtr]::Zero) { throw 'Unexpected external start' }
    (Get-Content -LiteralPath $ini -Encoding UTF8 -Raw) -replace '(update:\s+enabled: )true','$1false'  | Set-Content -LiteralPath $ini -Encoding UTF8
    Copy-Item -LiteralPath (Join-Path $build 'plugins\update\Update.dll') -Destination $update -Force
    'PASS incompatible DLL rejected without disabling the host'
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
    $pluginFolder = Join-Path $dir 'pluginfixture'
    New-Item -ItemType Directory -Path $pluginFolder | Out-Null
    Copy-Item -LiteralPath $fixture -Destination $pluginFolder
    @"
id: pluginfixture
name: Fixture
version: 1.0.0
api: 3
"@ | Set-Content -Encoding UTF8 -LiteralPath "$pluginFolder\plugin.yml"
    Send-HostCommand 0 0x8004
    Check-Module 'pluginfixture\PluginFixture' $false
    Send-HostCommand 3107
    Check-Module 'pluginfixture\PluginFixture' $true
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.PluginFixture') -ne $window) { throw 'Start hook missing' }
    function Check-Hooks([int]$start, [int]$reload, [int]$stop) {
        foreach ($name in 'Start','Reload','Stop') {
            $observed = [TrayGroupsDllTest]::GetProp($window, "Fixture.$name").ToInt64()
            if ($observed -ne (Get-Variable $name -ValueOnly)) { throw "Unexpected $name count: $observed" }
        }
    }
    Check-Hooks 1 0 0
    Send-HostCommand $commands.Resources
    Send-HostCommand $commands.Resources
    Check-Hooks 1 0 0
    Send-HostCommand 0 0x8004
    Check-Hooks 1 1 0
    Send-HostCommand 3107
    Check-Module 'pluginfixture\PluginFixture' $false
    Check-Hooks 1 1 1
    if (![TrayGroupsDllTest]::SetProp($window, 'Fixture.Reject', [IntPtr]1)) { throw 'Cannot arm start failure' }
    $disabled = Get-Content -LiteralPath $ini -Encoding UTF8 -Raw
    $retry = $disabled -replace "(pluginfixture'?:\s+enabled: )false",'$1true'
    if ($disabled -eq $retry) { throw 'Missing saved extension switch' }
    $retry | Set-Content -LiteralPath $ini -Encoding UTF8
    Send-HostCommand 0 0x8004
    Check-Module 'pluginfixture\PluginFixture' $false
    Check-Hooks 2 1 1
    [void][TrayGroupsDllTest]::SetProp($window, 'Fixture.Reject', [IntPtr]::Zero)
    Send-HostCommand 0 0x8004
    Check-Module 'pluginfixture\PluginFixture' $true
    Check-Hooks 3 1 1
    Send-HostCommand 3107
    Check-Hooks 3 1 2
    'PASS only started extensions receive reload and stop; failed start can be retried without duplicate callbacks'
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.PluginFixture') -ne [IntPtr]::Zero) { throw 'Stop hook missing' }
    'PASS dynamically discovered an independently built DLL and ran its start and stop hooks'
    # A stale command from an open popup must not switch a replacement extension.
    Rename-Item -LiteralPath "$pluginFolder\plugin.yml" -NewName 'disabled.yml'
    Send-HostCommand 0 0x8004
    Rename-Item -LiteralPath "$pluginFolder\disabled.yml" -NewName 'plugin.yml'
    Send-HostCommand 0 0x8004
    Send-HostCommand 3107
    Check-Module 'pluginfixture\PluginFixture' $false
    Send-HostCommand 3108
    Check-Module 'pluginfixture\PluginFixture' $true
    Send-HostCommand 3108
    Check-Module 'pluginfixture\PluginFixture' $false
    'PASS removed extension command does not address a replacement DLL'
    . "$PSScriptRoot\v3.ps1" -Fixture $root
    function Check-Demo([int]$value, [int]$retries=0) {
        if (!(Invoke-Tg '--plugin run demo ping' 0 $retries).ok -or [TrayGroupsDllTest]::GetProp($window,'TrayGroups.Demo').ToInt32() -ne $value) {
            throw "Expected ping=$value"
        }
    }
    $originalId = $app.Id
    $null = Invoke-Tg '--plugin run demo ping' 2
    $null = Invoke-Tg '--plugin enable demo'
    Check-Module 'demo\demo' $true
    Check-Demo 5
    $null = Invoke-Tg '--plugin run demo wrong' 2
    $null = Invoke-Tg '--form demo set count=17'
    Check-Demo 17
    $dialogResult = [IntPtr]::Zero
    $dialog = [IntPtr]::Zero
    try {
        foreach ($button in 2,1) {
            if (![TrayGroupsDllTest]::PostMessage($window,273,[IntPtr]3110,[IntPtr]::Zero)) { throw 'Missing settings command' }
            $until = [DateTime]::UtcNow.AddSeconds(3)
            do {
                Start-Sleep -Milliseconds 40
                $dialog = [TrayGroupsDllTest]::FindWindow('#32770','Demo · 1.0.0')
            } until ($dialog -ne [IntPtr]::Zero -or [DateTime]::UtcNow -gt $until)
            [uint32]$ownerId = 0
            [void][TrayGroupsDllTest]::GetWindowThreadProcessId($dialog,[ref]$ownerId)
            if ($ownerId -ne $app.Id) { throw 'Generated page missing' }
            $edit = [TrayGroupsDllTest]::GetDlgItem($dialog,401)
            if (!$edit.ToInt64() -or ![TrayGroupsDllTest]::GetDlgItem($dialog,411).ToInt64()) {throw 'Missing slider or edit'}
            [void][TrayGroupsDllTest]::Write($edit,12,[IntPtr]::Zero,'23')
            $null = Invoke-Tg '--form demo set count=31' 3
            if (![TrayGroupsDllTest]::SendMessageTimeout($dialog,273,[IntPtr]$button,[IntPtr]::Zero,2,3000,[ref]$dialogResult)) { throw 'Dialog timed out' }
            $dialog = [IntPtr]::Zero
            if ($button -eq 2) { Check-Demo 17 } else { Check-Demo 23 }
        }
    } finally {
        if ($dialog -ne [IntPtr]::Zero -and $ownerId -eq $app.Id) { [void][TrayGroupsDllTest]::PostMessage($dialog,273,[IntPtr]2,[IntPtr]::Zero) }
    }
    $null = Invoke-Tg '--plugin disable demo'
    Check-Module 'demo\demo' $false
    if ([TrayGroupsDllTest]::GetProp($window,'TrayGroups.Demo').ToInt64()) {throw 'Missing C stop hook'}
    if ($originalId -ne $app.Id -or !(Get-Content $ini -Raw -Encoding UTF8).Contains('interval_minutes: 1440 # preserve')) {throw 'Host or sibling config was replaced'}
    $manifest.Replace('name: Demo','name: Changed') | Set-Content -LiteralPath $demoFile -Encoding UTF8
    $null = Invoke-Tg '--plugin enable demo'
    Check-Demo 23
    Stop-Fixture
    Start-Fixture
    Check-Demo 23 10
    $null = Invoke-Tg '--plugin run demo crash' 2
    $state=Invoke-Tg '--plugin list' | Where-Object id -eq 'demo'
    if ($state.state -ne 'failed' -or $state.enabled -or !$state.configured) {throw 'Crashed worker status incorrect'}
    Check-Module Capture $true
    $null = Invoke-Tg '--plugin enable demo'
    Check-Demo 23
    'PASS extension crash leaves Capture and host running; explicit retry restarts only that extension'
    Stop-Fixture
    $manifest.Replace('version: 1.0.0','version: 1.0.1') | Set-Content -LiteralPath $demoFile -Encoding UTF8
    Start-Fixture
    Check-Module 'demo\demo' $false
    $null = Invoke-Tg '--plugin disable demo' 0 10
    if ((Invoke-Tg '--plugin list' | Where-Object id -eq 'demo').enabled) {throw 'Failed module stayed enabled'}
    'PASS V3 command and settings UI, cancel, busy, reload, unload, persistence, identity mismatch and disable after failure'
    Send-HostCommand 2103
    Send-HostCommand 10
    'PASS host and settings remain accessible with T off and after switching plugins'
} finally {
    Stop-Fixture
}
