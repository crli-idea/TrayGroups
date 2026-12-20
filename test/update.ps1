$ErrorActionPreference = 'Stop'
$compiler = 'C:\Environment\msys64\mingw64\bin\g++.exe'
if (!(Test-Path -LiteralPath $compiler)) { $compiler = (Get-Command g++.exe).Source }
$build = Join-Path $PSScriptRoot 'build'
$fixture = Join-Path $build 'update test'
New-Item -ItemType Directory -Path $fixture -Force | Out-Null
$test = Join-Path $build 'update.tests.exe'
& $compiler -std=c++17 -Os -s -static -fno-exceptions -fno-rtti -municode -o $test "$PSScriptRoot\update.tests.cpp" -lversion -lbcrypt -lwinhttp -luser32
if ($LASTEXITCODE) { throw 'Update test build failed.' }
& $test $fixture (Join-Path $build 'TrayGroups.exe')
if ($LASTEXITCODE) { throw 'Update tests failed.' }
