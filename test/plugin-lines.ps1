# Physical lines, including headers, comments and blanks. Attribute each source only once.
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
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
$counts = [ordered]@{}
foreach ($area in $areas.Keys) { $counts[$area] = 0 }
foreach ($folder in 'src','plugins') {
    foreach ($file in Get-ChildItem (Join-Path $project $folder) -Recurse -File -Include *.cpp,*.h,*.inl) {
        $path = $file.FullName.Substring($project.Length+1).Replace('\','/')
        foreach ($area in $areas.Keys) {
            if ($path -eq "src/app/plugins/$area.cpp" -or $path -match $areas[$area]) {
                $counts[$area] += [IO.File]::ReadAllLines($file.FullName).Length
                break
            }
        }
    }
}
$counts['Total'] = ($counts.Values | Measure-Object -Sum).Sum
$counts.GetEnumerator() | Select-Object @{n='Area';e={$_.Key}},@{n='Lines';e={$_.Value}}
