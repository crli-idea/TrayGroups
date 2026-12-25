param(
    [ValidateSet('TrayIcon','Groups','Capture','Resources','Wallpaper','Sshfs','Update')]
    [string]$Name = 'TrayIcon',
    [string]$Source,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'test\build\plugins')
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'src\Toolchain.ps1')
$OutputDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$extraFlags = @()
if ($Source) {
    $pluginName = [IO.Path]::GetFileNameWithoutExtension($Source)
    $sources = @($Source)
} elseif ($Name -eq 'TrayIcon') {
    $pluginName = 'TrayIcon'
    $sources = @(Join-Path $PSScriptRoot 'plugins\TrayIcon.cpp')
} else {
    $pluginName = @('Groups','Capture','Resources','Wallpaper','Sshfs','Update') | Where-Object { $_ -eq $Name }
    $sources = @(& "$PSScriptRoot\src\Sources.ps1" -Plugin $pluginName)
    $extraFlags = @("-DTG_FEATURE=$($pluginName)Plugin")
    if ($Name -eq 'Groups') { $extraFlags += '-DTG_GROUPS' }
}
if ($pluginName -notmatch '^[a-zA-Z0-9_-]+$') { throw 'Use letters, digits, underscore or hyphen for plugin names.' }
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$dll = Join-Path $OutputDirectory "$pluginName.dll"
$staging = "$dll.$PID.tmp"
try {
    & $compiler @compileFlags -shared -s -DUNICODE "-I$PSScriptRoot\src\common" @extraFlags -o $staging @sources @hostLibraries
    if ($LASTEXITCODE) { throw "Plugin build failed: $pluginName" }
    if (Test-Path -LiteralPath $dll) {
        [IO.File]::Replace($staging, $dll, [System.Management.Automation.Language.NullString]::Value)
    } else {
        [IO.File]::Move($staging, $dll)
    }
    Write-Output $dll
} finally {
    if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging }
}
