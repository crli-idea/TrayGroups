$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
$output = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$binary = Join-Path $output 'hang-watch.tests.exe'
& $compiler @compileFlags -municode -s -o $binary "$PSScriptRoot\hang-watch.tests.cpp" "$PSScriptRoot\..\src\app\HangWatch.cpp" -luser32 -lwtsapi32
if ($LASTEXITCODE) { throw 'Hang watch test build failed.' }
& $binary
if ($LASTEXITCODE) { throw "Hang watch desktop test failed: $LASTEXITCODE" }
