$ErrorActionPreference = 'Stop'
$binary = & "$PSScriptRoot\BuildHost.ps1" 'recovery-lifecycle'
$process = Start-Process -FilePath $binary -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(55000)) { throw 'Recovery lifecycle test timeout.' }
Get-Content -LiteralPath "$PSScriptRoot\build\recovery-lifecycle\report.txt" -Encoding UTF8
if ($process.ExitCode -ne 0) { throw "Recovery lifecycle test failed: $($process.ExitCode)" }
