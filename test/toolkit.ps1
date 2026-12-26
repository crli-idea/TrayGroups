$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\src\Toolchain.ps1"
$dir = New-Item -ItemType Directory -Force -Path "$PSScriptRoot\build"
$exe = Join-Path $dir 'toolkit.tests.exe'
& $compiler @compileFlags -D_WIN32_WINNT=0x0A00 "-I$PSScriptRoot\..\src\common" "$PSScriptRoot\toolkit.tests.cpp" -o $exe -luser32
if ($LASTEXITCODE) { throw 'Standalone toolkit build failed.' }
& $exe
if ($LASTEXITCODE) { throw 'Standalone toolkit test failed.' }
