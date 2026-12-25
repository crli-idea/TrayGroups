$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
$output = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$sources = @(
    (Join-Path $PSScriptRoot 'core-modules.tests.cpp'),
    (Join-Path $projectRoot 'src\config\TrayConfig.cpp'),
    (Join-Path $projectRoot 'src\config\Profile.cpp'),
    (Join-Path $projectRoot 'plugins\Groups\TrayIdentity.cpp'),
    (Join-Path $projectRoot 'plugins\Groups\TrayDiagnostics.cpp')
)
$binary = Join-Path $output 'core-modules.tests.exe'
& $compiler @compileFlags -s -o $binary @sources -luser32 -lgdi32 -lole32 -luuid -lyaml
if ($LASTEXITCODE -ne 0) { throw 'Core module build failed.' }
& $binary
if ($LASTEXITCODE -ne 0) { throw 'Core module tests failed.' }
