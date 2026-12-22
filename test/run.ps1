param([switch]$LayoutOnly)
$ErrorActionPreference = 'Stop'
$mingwBin = 'C:\Environment\msys64\mingw64\bin'
if (-not (Test-Path (Join-Path $mingwBin 'g++.exe'))) {
    $mingwBin = Split-Path -Parent (Get-Command g++.exe -ErrorAction Stop).Source
}
$projectRoot = Split-Path -Parent $PSScriptRoot
$buildOutput = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $buildOutput -Force | Out-Null
$resourceObject = Join-Path $buildOutput 'TrayGroups.resources.o'
Push-Location (Join-Path $projectRoot 'resources')
try {
    & (Join-Path $mingwBin 'windres.exe') -i TrayGroups.rc -o $resourceObject
    if ($LASTEXITCODE -ne 0) { throw 'Icon resource build failed.' }
} finally { Pop-Location }
$coreSources = @(& "$projectRoot\src\Sources.ps1")
& (Join-Path $mingwBin 'g++.exe') -std=c++17 -DNATIVE_TEST_BUILD= -Os -s -static -fno-exceptions -fno-rtti -municode -mwindows '-Wl,--nxcompat,--dynamicbase' -o "$buildOutput\TrayGroups.tests.exe" "$PSScriptRoot\TrayGroups.tests.cpp" @coreSources $resourceObject -lcomctl32 -lshell32 -luser32 -lgdi32 -lpsapi -luxtheme -lz -lwtsapi32 -ladvapi32 -lole32 -luuid -lsetupapi -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
function Invoke-TrayTest([string]$mode, [int]$seconds) {
    $options = @{ FilePath = "$buildOutput\TrayGroups.tests.exe"; WindowStyle = 'Hidden'; PassThru = $true }
    if ($mode) { $options.ArgumentList = $mode }
    $process = Start-Process @options
    if (!$process.WaitForExit($seconds * 1000)) { throw "TrayGroups.tests $mode timed out after $seconds seconds." }
    if ($mode -like '--layout*') { Get-Content -LiteralPath "$buildOutput\layout-test.txt" -Encoding UTF8 }
    if ($process.ExitCode) { throw "TrayGroups.tests $mode failed. See reports in test/build." }
}
Invoke-TrayTest '--layout' 30
Invoke-TrayTest '--layout96' 30
if ($LayoutOnly) { return }
Invoke-TrayTest '' 25
Invoke-TrayTest '--ui' 75
Invoke-TrayTest '--ui96' 75
Get-Content -LiteralPath "$buildOutput\self-test.txt","$buildOutput\ui-self-test.txt" -Encoding UTF8
