param([switch]$LayoutOnly)
$ErrorActionPreference = 'Stop'
$binary = & "$PSScriptRoot\BuildHost.ps1" 'TrayGroups'
function Invoke-TrayTest([string]$mode, [int]$seconds) {
    $options = @{ FilePath = $binary; WindowStyle = 'Hidden'; PassThru = $true }
    if ($mode) { $options.ArgumentList = $mode }
    $process = Start-Process @options
    if (!$process.WaitForExit($seconds * 1000)) { throw "TrayGroups.tests $mode timed out after $seconds seconds." }
    if ($mode -like '--layout*') { Get-Content -LiteralPath "$PSScriptRoot\build\layout-test.txt" -Encoding UTF8 }
    if ($process.ExitCode) { throw "TrayGroups.tests $mode failed. See reports in test/build." }
}
Invoke-TrayTest '--layout' 30
Invoke-TrayTest '--layout96' 30
if ($LayoutOnly) { return }
Invoke-TrayTest '' 25
Invoke-TrayTest '--ui' 75
Invoke-TrayTest '--ui96' 75
Get-Content -LiteralPath "$PSScriptRoot\build\self-test.txt","$PSScriptRoot\build\ui-self-test.txt" -Encoding UTF8
