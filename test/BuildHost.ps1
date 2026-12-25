param([Parameter(Mandatory=$true)][string]$Name)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $projectRoot 'src\Toolchain.ps1')
$output = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $output -Force | Out-Null
if (!(Test-Path -LiteralPath (Join-Path $output 'plugins\TrayIcon.dll'))) {
    $null = & "$projectRoot\build-plugin.ps1" -Name TrayIcon
}
$binary = Join-Path $output "$Name.tests.exe"
$resource = Join-Path $output "$Name.tests.o"
Push-Location (Join-Path $projectRoot 'resources')
try {
    & (Join-Path $mingwBin 'windres.exe') -i TrayGroups.rc -o $resource
    if ($LASTEXITCODE) { throw 'Test resource build failed.' }
} finally { Pop-Location }
$sources = @(& "$projectRoot\src\Sources.ps1")
& $compiler @compileFlags -s -DNATIVE_TEST_BUILD= -municode -mwindows '-Wl,--nxcompat,--dynamicbase' -o $binary "$PSScriptRoot\$Name.tests.cpp" @sources $resource @hostLibraries
if ($LASTEXITCODE) { throw "$Name test build failed." }
return $binary
