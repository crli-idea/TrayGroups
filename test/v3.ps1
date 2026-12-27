param([string]$Fixture)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
. "$project\src\Toolchain.ps1"
$caseDir = if ($Fixture) { $Fixture } else { Join-Path $PSScriptRoot ('build\v3\' + [guid]::NewGuid()) }
$demo = Join-Path $caseDir 'plugins\demo'
$demoFile = Join-Path $demo 'plugin.yml'
$program = Join-Path $caseDir 'TrayGroups.exe'
$config = Join-Path $caseDir 'groups.yml'
New-Item -ItemType Directory -Path $demo -Force | Out-Null
if (!$Fixture) {
    Copy-Item -LiteralPath "$PSScriptRoot\build\TrayGroups.exe" -Destination $program
    Copy-Item -LiteralPath "$PSScriptRoot\fixtures\panel.yml" -Destination $config
}
& "$mingwBin\gcc.exe" -std=c11 -Wall -Wextra -Werror -shared -Os -s "-I$project\src\common" "$PSScriptRoot\v3\demo.c" -o "$demo\demo.dll" -luser32
if ($LASTEXITCODE) {throw 'C plugin build failed'}
function Invoke-Tg([string]$line, [int]$expected=0, [int]$retries=0) {
    $info = [Diagnostics.ProcessStartInfo]::new($program, $line)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $info.StandardErrorEncoding = [Text.Encoding]::UTF8
    $child = [Diagnostics.Process]::Start($info)
    $stdout = $child.StandardOutput.ReadToEndAsync()
    $stderr = $child.StandardError.ReadToEndAsync()
    if (!$child.WaitForExit(9000)) {throw "$line timed out"}
    if ($child.ExitCode -eq 3 -and $retries -gt 0) {
        Start-Sleep -Milliseconds 80
        return Invoke-Tg $line $expected ($retries - 1)
    }
    if ($child.ExitCode -ne $expected) { throw "$line exit=$($child.ExitCode): $($stderr.Result)" }
    if ($expected) { return ($stderr.Result | ConvertFrom-Json) }
    return ($stdout.Result | ConvertFrom-Json)
}
Copy-Item -LiteralPath "$demo\demo.dll" -Destination "$caseDir\plugins\NoManifest.dll"
if ((Invoke-Tg '--plugin list').id -match 'nomanifest') {throw 'Unregistered DLL was discovered'}
$initial = (Get-FileHash -LiteralPath $config).Hash
$manifest = Get-Content -LiteralPath "$PSScriptRoot\v3\plugin.yml" -Encoding UTF8 -Raw
foreach ($bad in @($manifest.Replace('api: 3','api: 2'), $manifest.Replace('default: 5','default: 100'),
                    $manifest.Replace('entry: demo.dll','entry: ../demo.dll'), $manifest.Replace('count:', 'enabled:'))) {
    $bad | Set-Content -LiteralPath $demoFile -Encoding UTF8
    if ((Invoke-Tg '--plugin list').id -contains 'demo') { throw 'Invalid plugin manifest accepted' }
}
Copy-Item -LiteralPath "$PSScriptRoot\v3\plugin.yml" -Destination $demoFile -Force
$item = Invoke-Tg '--plugin list' | Where-Object id -eq 'demo'
if (!$item -or $item.enabled -or $item.commands -notcontains 'ping' -or $item.version -ne '1.0.0') { throw 'Bad extension metadata' }
$fields = Invoke-Tg '--form demo schema'
if ($fields.Count -ne 2 -or $fields[0].control -ne 'slider' -or $fields[1].type -ne 'boolean') { throw 'Bad form schema' }
$preview = Invoke-Tg '--form demo set --dry-run count=22 visible=false'
if ($preview.count -ne 22 -or $preview.visible -or (Invoke-Tg '--form demo show').count -ne 5) { throw 'Invalid form preview' }
foreach ($bad in 'count=0','count=100','count=9 visible=yes','count=7 count=8','enabled=true','undeclared=1') {
    if (!(Invoke-Tg "--form demo set $bad" 2).error) { throw "Missing validation for $bad" }
}
if ((Get-FileHash -LiteralPath $config).Hash -ne $initial) {throw 'Preview or bad input wrote YAML'}
'PASS V3 C plugin metadata, manifest rejection, CLI schema, defaults and atomic preview'

if (!$Fixture) {
    @"
plugins:
  demo:
    count: 100
  capture:
    enabled: true
"@ | Set-Content -LiteralPath $config -Encoding UTF8
    $missing=Invoke-Tg '--plugin list' | Where-Object id -eq 'capture'
    if (!$missing.configured -or $missing.enabled -or $missing.state -ne 'missing' -or $missing.version) {throw 'Missing DLL reported as enabled'}
    if ((Invoke-Tg '--form demo set --dry-run count=10').count -ne 10) {throw 'Unable to correct invalid value'}
    'PASS missing package and validation after patch'
}
