param(
    [ValidateSet('TrayIcon','Groups','Resources','Update','Sshfs','Capture','Wallpaper')][string[]]$Plugin,
    [string]$Base = 'HEAD',
    [switch]$List,
    [switch]$RealCapture
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
. "$PSScriptRoot\areas.ps1"
$tests = @{Capture='capture\run'; Wallpaper='wallpaper'; Sshfs='sshfs-watch'; Groups='cli'}
$scope = $Plugin
if (!$scope) {
    $paths = @(git -C $project diff --name-only --no-renames $Base -- src plugins resources defaults build.ps1 build-plugin.ps1)
    if ($LASTEXITCODE) { throw 'Cannot determine changed files.' }
    $paths += @(git -C $project ls-files --others --exclude-standard -- src plugins resources defaults)
    if ($LASTEXITCODE) { throw 'Cannot determine new files.' }
    $scope = @($paths | Where-Object { $_ -ne 'src/common/AppVersion.h' } | ForEach-Object {
        $area = Get-Area $_
        if ($area -in 'Configuration','Host and shared') {
            'All'
        } else { $area }
    })
}
if (!$scope) { return 'No plugin changes detected.' }
if ('All' -in $scope) {
    if ($List) { return 'Shared interface or host: build.ps1 + test/run-all.ps1 (resident must be closed)' }
    if (Get-Process TrayGroups -ErrorAction SilentlyContinue) {throw 'Shared changes need full tests. Close the resident TrayGroups first.'}
    & "$project\build.ps1"
    & "$PSScriptRoot\run-all.ps1"
    return
}
$selected = @($areas.Keys | Where-Object { $_ -in $scope })
if ($List) { return $selected }
. "$project\src\Toolchain.ps1"
$dir = (New-Item -ItemType Directory -Path "$PSScriptRoot\build\isolated" -Force).FullName
$smoke = "$dir\plugin-smoke.exe"
Push-Location "$project\resources"
try {
    & "$mingwBin\windres.exe" -i TrayGroups.rc -o "$dir\host.o"
    if ($LASTEXITCODE) { throw 'Host resource build failed' }
} finally { Pop-Location }
& $compiler @compileFlags -municode -s -o $smoke "$PSScriptRoot\plugin-smoke.cpp" "$dir\host.o" -luser32 -lshell32 -lcomctl32 -lgdi32
if ($LASTEXITCODE) { throw 'Isolated host build failed' }
foreach ($name in $selected) {
    Write-Output "Testing $name"
    $dll = & "$project\build-plugin.ps1" -Name $name
    $extra = @()
    if ($name -eq 'Capture' -and $RealCapture) { $extra += '--capture' }
    & $smoke $dll $dir $name @extra
    if ($LASTEXITCODE) { throw "$name DLL check failed: $LASTEXITCODE" }
    if ($name -eq 'Update') {
        & "$project\build.ps1" -UpdaterOnly
        & "$PSScriptRoot\update.ps1" -Executable $smoke
    }
    elseif ($tests[$name]) { & "$PSScriptRoot\$($tests[$name]).ps1" }
    if ($name -eq 'Groups') { & "$PSScriptRoot\core-modules.ps1" }
}
