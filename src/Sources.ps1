param([switch]$Production, [switch]$All, [string]$Plugin)
# The host keeps the read-only CLI and emergency recovery even with no DLLs.
$shared = @(
    'session\TrayProbe.cpp'
    'tray\TrayIdentity.cpp'
    'tray\TrayPanel.cpp'
    'explorer\TrayAccess.cpp'
    'explorer\TrayGuid.cpp'
)
$modules = $shared + @(
    'session\TraySession.cpp'
    'session\TrayRecovery.cpp'
    'config\TrayConfig.cpp'
    'config\Profile.cpp'
    'tray\TrayDiagnostics.cpp'
    'app\Plugins.cpp'
    'app\TrayMenu.cpp'
    'app\TrayGroups.cpp'
    'app\SettingsWindow.cpp'
    'ui\TrayPopup.cpp'
    'ui\TrayInspector.cpp'
)
$features = [ordered]@{
    Groups = $shared + @('session\TrayForwarding.cpp')
    Capture = @('capture\ScreenCaptureTimer.cpp')
    Resources = @()
    Wallpaper = @('ui\WallpaperPage.cpp','wallpaper\DesktopWallpaper.cpp')
    Sshfs = @('app\SshfsTarget.cpp','app\SshfsWatch.cpp')
    Update = @()
}
if ($Plugin) {
    if (!$features.Contains($Plugin)) { throw "Unknown project plugin $Plugin" }
    $modules = @('app\FeatureEntry.cpp', "app\plugins\$Plugin.cpp") + $features[$Plugin]
} elseif (!$Production) {
    # The native test harness links the same adapters with a fake encoder.
    foreach ($name in $features.Keys) {
        $modules += "app\plugins\$name.cpp"
        $modules += $features[$name]
    }
    if ($All) { $modules += 'app\FeatureEntry.cpp' }
    else { $modules = $modules | Where-Object { $_ -ne 'capture\ScreenCaptureTimer.cpp' } }
}
foreach ($module in ($modules | Select-Object -Unique)) {
    Join-Path $PSScriptRoot $module
}
