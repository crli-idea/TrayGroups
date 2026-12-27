$ErrorActionPreference = 'Stop'
$binary = & "$PSScriptRoot\BuildHost.ps1" 'recovery-lifecycle'
$plugins = Join-Path $PSScriptRoot 'build\recovery-lifecycle\portable\plugins'
New-Item -ItemType Directory -Path $plugins -Force | Out-Null
foreach ($package in (& "$PSScriptRoot\..\src\Packages.ps1")) {
    Copy-Item -LiteralPath "$PSScriptRoot\build\plugins\$($package.Id)" -Destination $plugins -Recurse -Force
}
$process = Start-Process -FilePath $binary -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(55000)) { throw 'Recovery lifecycle test timeout.' }
Get-Content -LiteralPath "$PSScriptRoot\build\recovery-lifecycle\report.txt" -Encoding UTF8
if ($process.ExitCode -ne 0) { throw "Recovery lifecycle test failed: $($process.ExitCode)" }
