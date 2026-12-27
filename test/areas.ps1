$areas = [ordered]@{
    Groups = '^(plugins/Groups/|src/config/TrayConfig\.)'
    TrayIcon = '^plugins/TrayIcon\.cpp$'
    Resources = '^src/common/NativeResources\.h$'
    Update = '^src/update/'
    Sshfs = '^src/app/Sshfs'
    Capture = '^src/capture/'
    Wallpaper = '^src/(wallpaper/|ui/WallpaperPage\.)'
    Configuration = '^src/config/'
    'Host and shared' = '.'
}
function Get-Area([string]$Path) {
    if ($Path -match '^plugins/([^/]+)/plugin\.yml$' -and $areas.Contains($Matches[1])) { return $Matches[1] }
    foreach ($area in $areas.Keys) {
        if ($Path -eq "src/app/plugins/$area.cpp" -or $Path -match $areas[$area]) { return $area }
    }
}
