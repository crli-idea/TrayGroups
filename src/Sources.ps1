param([switch]$Production)

# Integration tests supply the entry point and fake encoder. Both builds link these modules.
$modules = @(
    'app\TrayMenu.cpp'
    'app\TrayGroups.cpp'
    'app\SshfsWatch.cpp'
    'app\SettingsWindow.cpp'
    'app\ResourceWindow.cpp'
    'session\TraySession.cpp'
    'session\TrayForwarding.cpp'
    'session\TrayRecovery.cpp'
    'config\TrayConfig.cpp'
    'tray\TrayIdentity.cpp'
    'tray\TrayPanel.cpp'
    'tray\TrayDiagnostics.cpp'
    'explorer\TrayAccess.cpp'
    'explorer\TrayGuid.cpp'
    'ui\TrayPopup.cpp'
    'ui\TrayInspector.cpp'
    'ui\WallpaperPage.cpp'
    'wallpaper\DesktopWallpaper.cpp'
)
if ($Production) {
    $modules += 'capture\ScreenCaptureTimer.cpp'
}
foreach ($module in $modules) {
    Join-Path $PSScriptRoot $module
}
