param([switch]$HostOnly, [switch]$UpdaterOnly)
$ErrorActionPreference = 'Stop'
if (!$HostOnly -and !$UpdaterOnly) {
    foreach ($plugin in @('TrayIcon','Groups','Capture','Resources','Wallpaper','Sshfs','Update')) {
        & "$PSScriptRoot\build-plugin.ps1" -Name $plugin
    }
}
. (Join-Path $PSScriptRoot 'src\Toolchain.ps1')
$buildOutput = Join-Path $PSScriptRoot 'test\build'
New-Item -ItemType Directory -Path $buildOutput -Force | Out-Null
function Build-Resource([string]$name) {
    $object = Join-Path $buildOutput "$name.resources.o"
    Push-Location (Join-Path $PSScriptRoot 'resources')
    try {
        & (Join-Path $mingwBin 'windres.exe') -D EMBED_PLUGINS -i "$name.rc" -o $object
        if ($LASTEXITCODE) {throw "$name resource build failed"}
    } finally { Pop-Location }
    return $object
}
$flags = $compileFlags + @('-s','-municode','-mwindows','-Wl,--nxcompat,--dynamicbase')
if (!$UpdaterOnly) {
    $resourceObject = Build-Resource 'TrayGroups'
    $sources = @(& "$PSScriptRoot\src\Sources.ps1" -Production)
    & $compiler @flags -o "$buildOutput\TrayGroups.exe" @sources $resourceObject @hostLibraries
    if ($LASTEXITCODE) {throw 'Production build failed'}
    Write-Output "Production executable: $buildOutput\TrayGroups.exe"
}
$updateResource = Build-Resource 'Updater'
& $compiler @flags -o "$buildOutput\update.exe" "$PSScriptRoot\src\update\Updater.cpp" "$PSScriptRoot\src\config\Profile.cpp" $updateResource -lcomctl32 -lwinhttp -lbcrypt -lversion -lyaml
if ($LASTEXITCODE) {throw 'Standalone updater build failed'}
Write-Output "Standalone upgrade: $buildOutput\update.exe"
