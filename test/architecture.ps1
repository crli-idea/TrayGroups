$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\src')).Path
$allowed = @{
    common = @()
    config = @('common')
    Groups = @('common','config','ui','app')
    capture = @('common','config')
    wallpaper = @('common','config')
    ui = @('common','wallpaper')
    update = @('common','config')
    app = @('common','config','Groups','ui','capture','wallpaper','update')
}
$packages = @(& "$source\Packages.ps1")
if (!$packages.Count -or ($packages | Group-Object Id | Where-Object Count -ne 1)) {throw 'Missing or duplicate package IDs'}
foreach ($unit in 'app\Plugins.h','app\Plugins.cpp','app\FeatureApi.h','update\Bundle.h') {
    if (Select-String -LiteralPath "$source\$unit" -Quiet -Pattern '\bPluginId\b|\bbuiltins\b|\bPluginCount\b|--sshfs-|\bNames\[\]') {
        throw "$unit cannot hard-code a plugin registry or helper route; see AGENTS.md"
    }
}
if (Select-String -LiteralPath "$source\..\resources\TrayGroups.rc" -Quiet -Pattern '\.dll"') {throw 'Use the release catalog for DLL resources'}
if (Select-String -LiteralPath "$source\app\SettingsWindow.cpp" -Quiet -Pattern '\.Has\(L"') {
    throw 'The settings window must check capabilities instead of naming plugins'
}
$units = @(& "$source\Sources.ps1" -All) + (Join-Path $source 'update\Updater.cpp')
$hostSources = @(& "$source\Sources.ps1" -Production)
if ($hostSources -match '\\plugins\\Groups\\|\\(SshfsTarget|SshfsWatch|TrayForwarding|ResourceWindow|ScreenCaptureTimer|WallpaperPage|DesktopWallpaper)\.cpp$') {
    throw 'A plugin implementation leaked into the production host.'
}
foreach ($plugin in $packages.Name) {
    $pluginUnits = @(& "$source\Sources.ps1" -Plugin $plugin)
    if ($plugin -ne 'Groups' -and $pluginUnits -match '\\plugins\\Groups\\') { throw "Groups leaked into $plugin" }
    if ($plugin -eq 'Groups' -and $pluginUnits -notmatch '\\plugins\\Groups\\|\\FeatureEntry.cpp$') { throw 'Groups linked a host implementation' }
    if ($pluginUnits -match '\\(Profile|TrayConfig)\.cpp$') {
        throw "Host settings writer leaked into $plugin"
    }
}
$featureHeaders = @{
    Capture = 'CaptureTimer.h'
    Resources = 'NativeResources.h'
    Sshfs = 'SshfsWatch.h'
    Wallpaper = 'WallpaperPage.h'
    Update = 'UpdateHost.h'
}
$files = Get-ChildItem -LiteralPath $source -File -Recurse | Where-Object Extension -in '.cpp','.h','.inl'
$groupDir = (Resolve-Path "$source\..\plugins\Groups").Path
$files += Get-ChildItem -LiteralPath $groupDir -File | Where-Object Extension -in '.cpp','.h'
function RelativePath($path) {
    if ($path.StartsWith("$groupDir\")) { return "Groups\$([IO.Path]::GetFileName($path))" }
    if (!$path.StartsWith("$source\")) { throw "Invalid source path: $path" }
    $path.Substring($source.Length + 1)
}
foreach ($file in $files) {
    $relative = RelativePath $file.FullName
    if ($relative -notlike 'update\*' -and (Select-String -LiteralPath $file.FullName -Quiet -Pattern 'groups\.ini|TrayGroupsPluginV1|TrayGroupsFeatureV5|TG_ABI_V1|Migration\.h')) {
        throw "Legacy migration or plugin ABI leaked into $relative"
    }
    $module = $relative.Split('\')[0]
    if (!$allowed.ContainsKey($module)) { throw "Unknown source module in $relative" }
    if ($file.Extension -eq '.cpp' -and $file.FullName -notin $units) { throw "Missing build source $relative" }
    foreach ($match in Select-String -LiteralPath $file.FullName -Pattern '^\s*#\s*include\s*"([^"]+)"') {
        $include = $match.Matches[0].Groups[1].Value
        if ($relative -like 'app\plugins\*' -or $file.Name -eq 'FeatureEntry.cpp') {
            $headers = @('FeatureApi.h','Win32.h','NativeHandles.h','DebugLog.h','PluginApi.h','AppVersion.h',$featureHeaders[$file.BaseName])
            if ([IO.Path]::GetFileName($include) -notin $headers) { throw "$relative must not depend on $include" }
        }
        if ($include -like '*.cpp') { throw "$relative must link $include instead of including it" }
        if ($include -like '*.inl') { throw "$relative must link the window implementation" }
        if ($file.Name -in 'SettingsWindow.cpp','Dialogs.h','SettingsDraft.h' -and
            [IO.Path]::GetFileName($include) -eq 'Application.h') { throw "$relative must not depend on the host" }
        $target = (Resolve-Path -LiteralPath (Join-Path $file.DirectoryName $include)).Path
        if ($relative -like 'common\tg\*' -and (RelativePath $target) -notlike 'common\tg\*') {
            throw "Optional helpers must be independent: $relative -> $include"
        }
        $dependency = (RelativePath $target).Split('\')[0]
        if ($module -eq 'app' -and $dependency -eq 'Groups' -and [IO.Path]::GetFileName($target) -notin 'GroupApi.h','TrayPopup.h') {
            throw "$relative bypasses the Groups interface with $include"
        }
        if ($module -eq 'Groups' -and $dependency -ne 'Groups' -and
            (RelativePath $target) -notmatch '^(common\\|config\\(PortableIni|TrayConfig)\.h$|ui\\TraySettingsIds\.h$|app\\FeatureApi\.h$)') {
            throw "$relative must not depend on $include"
        }
        if ($dependency -ne $module -and $dependency -notin $allowed[$module]) { throw "$relative -> $include" }
    }
}
Write-Output "PASS source dependencies and build list ($($files.Count) files)"
