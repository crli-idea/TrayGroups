$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
$output = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$binary = Join-Path $output 'sshfs-watch.tests.exe'
& $compiler @compileFlags -municode -s -o $binary "$PSScriptRoot\sshfs-watch.tests.cpp" "$PSScriptRoot\..\src\app\SshfsWatch.cpp" "$PSScriptRoot\..\src\app\SshfsTarget.cpp" "$PSScriptRoot\..\src\config\Profile.cpp" -lyaml -luser32 -lwtsapi32 -lmpr -ladvapi32
if ($LASTEXITCODE) { throw 'SSHFS watch test build failed.' }
& $binary
if ($LASTEXITCODE) { throw "SSHFS watch test failed: $LASTEXITCODE" }
