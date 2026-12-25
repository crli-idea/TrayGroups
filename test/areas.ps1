$areas = [ordered]@{
    TrayIcon = '^plugins/'
    Groups = '^src/(app/GroupApi\.h|session/TrayForwarding\.cpp)$'
    Resources = '^src/common/NativeResources\.h$'
    Update = '^src/update/'
    Sshfs = '^src/app/Sshfs'
    Capture = '^src/capture/'
    Wallpaper = '^src/(wallpaper/|ui/WallpaperPage\.)'
    'Tray core' = '^src/(explorer|session|tray)/'
    Configuration = '^src/config/'
    'Host and shared' = '.'
}
function Get-Area([string]$Path) {
    foreach ($area in $areas.Keys) {
        if ($Path -eq "src/app/plugins/$area.cpp" -or $Path -match $areas[$area]) { return $area }
    }
}
