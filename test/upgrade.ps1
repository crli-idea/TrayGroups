param([Parameter(Mandatory=$true)][string]$Previous, [Parameter(Mandatory=$true)][string]$ReleaseDirectory)
$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'
$root = Join-Path $build ('upgrade\' + [guid]::NewGuid())
$exe = Join-Path $root 'TrayGroups.exe'
$tool = Join-Path $root 'update.exe'
$ini = Join-Path $root 'groups.ini'
$yaml = Join-Path $root 'groups.yml'
New-Item -ItemType Directory -Path "$root\plugins" -Force | Out-Null
Copy-Item -LiteralPath $Previous -Destination $exe
Copy-Item -LiteralPath "$build\update.exe" -Destination $tool
'third-party' | Set-Content -LiteralPath "$root\plugins\untouched.txt"
function Install([int]$expected) {
    $run = Start-Process -FilePath $tool -ArgumentList '--install' -PassThru -WindowStyle Hidden
    if (!$run.WaitForExit(90000) -or $run.ExitCode -ne $expected) { throw "Unexpected update.exe exit $($run.ExitCode) expected=$expected" }
}
function Assert-Same($a,$b) {
    if ((Get-FileHash -LiteralPath $a).Hash -ne (Get-FileHash -LiteralPath $b).Hash) {throw "Different files: $a and $b"}
}
'plugins: [' | Set-Content -LiteralPath $yaml
Install 1
Assert-Same $exe $Previous
Remove-Item -LiteralPath $yaml
@"
[Settings]
FoldOriginalIcons=0
[Plugins]
SSHFS=0
[Programs]
fixture.exe=Test
[Capture]
IntervalMinutes=1439
OutputDirectory=relative-folder
"@ | Set-Content -LiteralPath $ini -Encoding UTF8
$before = (Get-FileHash -LiteralPath $ini).Hash
try {
    Install 0
    Assert-Same $exe "$ReleaseDirectory\TrayGroups.exe"
    Assert-Same "$root\data\backup\TrayGroups-previous.exe" $Previous
    foreach ($package in Get-ChildItem -LiteralPath "$ReleaseDirectory\plugins" -Directory) {
        $id=$package.Name
        Assert-Same "$root\plugins\$id\$id.dll" "$ReleaseDirectory\plugins\$id\$id.dll"
        Assert-Same "$root\plugins\$id\plugin.yml" "$ReleaseDirectory\plugins\$id\plugin.yml"
    }
    $profile = Get-Content -LiteralPath $yaml -Raw -Encoding UTF8
    if ($profile -notmatch 'fixture\.exe.+Test' -or $profile -notmatch 'interval_minutes: 1439' -or
        $profile -notmatch 'output_directory: .?relative-folder' -or (Get-FileHash -LiteralPath $ini).Hash -ne $before -or
        (Get-Content -LiteralPath "$root\plugins\untouched.txt") -ne 'third-party') {throw 'Migration changed or lost user data'}
    'PASS standalone update.exe refuses malformed YAML, upgrades an old EXE, imports INI and preserves third-party files'
} finally {
    $fixture = @(Get-Process -Name TrayGroups -ErrorAction SilentlyContinue | Where-Object Path -eq $exe)
    if ($fixture.Count) {
        $stop = Start-Process -FilePath $exe -ArgumentList '--stop' -PassThru -WindowStyle Hidden
        if (!$stop.WaitForExit(5000)) {throw 'Stop request timed out'}
        foreach ($p in $fixture) { if (!$p.WaitForExit(12000)) {throw 'Upgrade test did not shut down'} }
    }
}
Install 1
Assert-Same "$root\data\backup\TrayGroups-previous.exe" $Previous
'PASS standalone updater rejects a repeated install without replacing the backup'
