$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\src')).Path
$allowed = @{
    common = @()
    config = @('common')
    tray = @('common','config')
    explorer = @('common','tray')
    session = @('common','config','tray','explorer')
    capture = @('common','config')
    wallpaper = @('common','config')
    ui = @('common','tray','wallpaper')
    update = @('common')
    app = @('common','config','tray','session','ui','capture','wallpaper','update')
}
$units = @(& "$source\Sources.ps1" -Production) + (Join-Path $source 'update\Updater.cpp')
$files = Get-ChildItem -LiteralPath $source -File -Recurse | Where-Object Extension -in '.cpp','.h','.inl'
foreach ($file in $files) {
    $relative = $file.FullName.Substring($source.Length + 1)
    $module = $relative.Split('\')[0]
    if (!$allowed.ContainsKey($module)) { throw "Unknown source module in $relative" }
    if ($file.Extension -eq '.cpp' -and $file.FullName -notin $units) { throw "Missing build source $relative" }
    foreach ($match in Select-String -LiteralPath $file.FullName -Pattern '^\s*#\s*include\s*"([^"]+)"') {
        $include = $match.Matches[0].Groups[1].Value
        if ($include -like '*.cpp') { throw "$relative must link $include instead of including it" }
        if ($include -like '*.inl' -and $file.Name -ne 'TrayGroups.cpp') { throw "$relative includes a private host view" }
        $target = (Resolve-Path -LiteralPath (Join-Path $file.DirectoryName $include)).Path
        if (!$target.StartsWith("$source\", [StringComparison]::OrdinalIgnoreCase)) { throw "$relative includes outside src, $include" }
        $dependency = $target.Substring($source.Length + 1).Split('\')[0]
        if ($dependency -ne $module -and $dependency -notin $allowed[$module]) { throw "$relative -> $include" }
    }
}
Write-Output "PASS source dependencies and build list ($($files.Count) files)"
