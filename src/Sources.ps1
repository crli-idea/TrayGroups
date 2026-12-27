param([switch]$Production, [switch]$All, [string]$Plugin)
# Groups is built only into its DLL. The native test host links all adapters directly.
$groups = @('Groups','TraySession','TrayRecovery','TrayForwarding','TrayIdentity','TrayPanel','TrayDiagnostics',
            'TrayAccess','TrayGuid','TrayPopup','TrayInspector') | ForEach-Object { "..\plugins\Groups\$_.cpp" }
$modules = @(
    'config\TrayConfig.cpp'
    'config\Profile.cpp'
    'app\Plugins.cpp'
    'app\PluginProcess.cpp'
    'app\ExtensionPages.cpp'
    'app\TrayMenu.cpp'
    'app\TrayGroups.cpp'
    'app\SettingsWindow.cpp'
)
$features = [ordered]@{
    Groups = $groups
    Capture = @('capture\ScreenCaptureTimer.cpp')
    Resources = @()
    Wallpaper = @('ui\WallpaperPage.cpp','wallpaper\DesktopWallpaper.cpp')
    Sshfs = @('app\SshfsTarget.cpp','app\SshfsWatch.cpp')
    Update = @()
}
foreach ($name in @($features.Keys)) {
    if ($name -ne 'Groups') { $features[$name] += "app\plugins\$name.cpp" }
}
if ($Plugin) {
    if ($Plugin -eq 'TrayIcon') { return [IO.Path]::GetFullPath("$PSScriptRoot\..\plugins\TrayIcon.cpp") }
    if (!$features.Contains($Plugin)) { throw "Unknown project plugin $Plugin" }
    $modules = @('app\FeatureEntry.cpp') + $features[$Plugin]
} elseif (!$Production) {
    # The native test harness links the same adapters with a fake encoder.
    foreach ($name in $features.Keys) {
        $modules += $features[$name]
    }
    if ($All) { $modules += 'app\FeatureEntry.cpp' }
    else { $modules = $modules | Where-Object { $_ -ne 'capture\ScreenCaptureTimer.cpp' } }
}
foreach ($module in ($modules | Select-Object -Unique)) {
    [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $module))
}
