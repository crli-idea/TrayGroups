param([string]$Executable = (Join-Path $PSScriptRoot 'build\TrayGroups.exe'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
$build = Join-Path $PSScriptRoot 'build'
$fixture = Join-Path $build ('update test\' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $fixture -Force | Out-Null
$test = Join-Path $build 'update.tests.exe'
& $compiler @compileFlags -s -municode -o $test "$PSScriptRoot\update.tests.cpp" -lversion -lbcrypt -lwinhttp -luser32
if ($LASTEXITCODE) { throw 'Update test build failed.' }
& $test $fixture $Executable
if ($LASTEXITCODE) { throw 'Update tests failed.' }
