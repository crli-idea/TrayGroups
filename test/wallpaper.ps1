$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
$output = Join-Path $PSScriptRoot 'build\wallpaper'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$binary = Join-Path $output 'wallpaper.tests.exe'
& $compiler @compileFlags -DNATIVE_TEST_BUILD -D_WIN32_WINNT=0x0A00 -s -municode -o $binary "$PSScriptRoot\wallpaper.tests.cpp" "$projectRoot\src\wallpaper\DesktopWallpaper.cpp" "$projectRoot\src\config\Profile.cpp" -lyaml -lole32 -luuid -lshell32 -lsetupapi -ladvapi32 -lgdi32 -luser32
if ($LASTEXITCODE -ne 0) { throw 'Wallpaper test build failed.' }
& $binary $output
if ($LASTEXITCODE -ne 0) { throw 'Wallpaper tests failed.' }
