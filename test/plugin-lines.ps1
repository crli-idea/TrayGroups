# Physical lines, including headers, comments and blanks. Attribute each source only once.
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
. "$PSScriptRoot\areas.ps1"
$counts = [ordered]@{}
foreach ($area in $areas.Keys) { $counts[$area] = 0 }
foreach ($folder in 'src','plugins') {
    foreach ($file in Get-ChildItem (Join-Path $project $folder) -Recurse -File -Include *.cpp,*.h,*.inl) {
        $path = $file.FullName.Substring($project.Length+1).Replace('\','/')
        $counts[(Get-Area $path)] += [IO.File]::ReadAllLines($file.FullName).Length
    }
}
$counts['Total'] = ($counts.Values | Measure-Object -Sum).Sum
$counts.GetEnumerator() | Select-Object @{n='Area';e={$_.Key}},@{n='Lines';e={$_.Value}}
