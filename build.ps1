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
$resourceObject = Join-Path $buildOutput 'TrayGroups.resources.o'
Push-Location (Join-Path $PSScriptRoot 'resources')
try {
    $updater = Join-Path $buildOutput 'TrayGroups.Update.exe'
    $updateResource = Join-Path $buildOutput 'Updater.resources.o'
    & (Join-Path $mingwBin 'windres.exe') -i Updater.rc -o $updateResource
    if ($LASTEXITCODE -ne 0) { throw 'Update resource build failed.' }
    & $compiler @compileFlags -s -municode -mwindows '-Wl,--nxcompat,--dynamicbase' -o $updater "$PSScriptRoot\src\update\Updater.cpp" $updateResource -lcomctl32 -lwinhttp -lbcrypt -lversion
    if ($LASTEXITCODE -ne 0) { throw 'Updater build failed.' }
    if ($UpdaterOnly) { return }
    & (Join-Path $mingwBin 'windres.exe') -D EMBED_UPDATER -i TrayGroups.rc -o $resourceObject
    if ($LASTEXITCODE -ne 0) { throw 'Icon resource build failed.' }
} finally { Pop-Location }
$sources = @(& "$PSScriptRoot\src\Sources.ps1" -Production)
& $compiler @compileFlags -s -municode -mwindows '-Wl,--nxcompat,--dynamicbase' -o "$buildOutput\TrayGroups.exe" @sources $resourceObject @hostLibraries
if ($LASTEXITCODE -ne 0) { throw 'Production build failed.' }
Write-Output "Production executable: $buildOutput\TrayGroups.exe"
