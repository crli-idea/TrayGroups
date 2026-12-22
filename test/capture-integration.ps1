$ErrorActionPreference = 'Stop'
$binary = & "$PSScriptRoot\BuildHost.ps1" 'capture-integration'
$process = Start-Process -FilePath $binary -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(15000)) { throw 'Capture integration test timed out.' }
Get-Content "$PSScriptRoot\build\capture-integration\report.txt"
if ($process.ExitCode -ne 0) { throw 'Capture integration test failed.' }
