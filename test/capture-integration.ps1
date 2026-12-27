$ErrorActionPreference = 'Stop'
$binary = & "$PSScriptRoot\BuildHost.ps1" 'capture-integration'
$plugins = "$PSScriptRoot\build\capture-integration\plugins"
New-Item -ItemType Directory -Force -Path $plugins | Out-Null
foreach ($package in (& "$PSScriptRoot\..\src\Packages.ps1")) {
    Copy-Item -LiteralPath "$PSScriptRoot\build\plugins\$($package.Id)" -Destination $plugins -Recurse -Force
}
$process = Start-Process -FilePath $binary -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(15000)) { throw 'Capture integration test timed out.' }
Get-Content "$PSScriptRoot\build\capture-integration\report.txt"
if ($process.ExitCode -ne 0) { throw 'Capture integration test failed.' }
