param([switch]$Production)

# Integration tests supply the entry point and fake encoder. Both builds link these modules.
$modules = @(
    'app\TraySession.cpp'
    'app\TrayForwarding.cpp'
    'app\TrayRecovery.cpp'
    'config\TrayConfig.cpp'
    'tray\TrayIdentity.cpp'
    'tray\TrayPanel.cpp'
    'tray\TrayDiagnostics.cpp'
    'explorer\TrayAccess.cpp'
    'explorer\TrayGuid.cpp'
    'ui\TrayInspector.cpp'
    'ui\WallpaperPage.cpp'
    'wallpaper\DesktopWallpaper.cpp'
)
if ($Production) {
    $modules += 'app\TrayGroups.cpp', 'capture\ScreenCaptureTimer.cpp'
}
foreach ($module in $modules) {
    Join-Path $PSScriptRoot $module
}
