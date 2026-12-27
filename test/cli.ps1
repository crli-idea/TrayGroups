param([string]$Executable)
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\architecture.ps1"
$project = Split-Path -Parent $PSScriptRoot
$output = Join-Path $PSScriptRoot 'build\cli'
New-Item -ItemType Directory -Path $output -Force | Out-Null
. (Join-Path $PSScriptRoot '..\src\Toolchain.ps1')
# Link the real tray session without the window host, UI, capture or wallpaper implementations.
$sources = @(Join-Path $PSScriptRoot 'tray-cli.tests.cpp')
$sources += & "$project\src\Sources.ps1" | Where-Object { $_ -match '\\config\\|\\plugins\\Groups\\(Tray(?!Popup|Inspector))' }
$binary = Join-Path $output 'tray-cli.tests.exe'
$fixture = Join-Path $PSScriptRoot 'fixtures\panel.yml'
& $compiler @compileFlags -s -municode -o $binary @sources -luser32 -lgdi32 -lole32 -luuid -lshell32 -lpsapi -lyaml
if ($LASTEXITCODE) { throw 'Tray CLI build failed.' }
& $binary $fixture
if ($LASTEXITCODE) { throw 'Tray CLI cases failed.' }

# Validate the wire format and exact order independently of the C++ model.
$all = & $binary $fixture --list | ConvertFrom-Json
if ($LASTEXITCODE -or $all.total -ne 18 -or $all.icons.Count -ne 18) { throw 'Wrong snapshot size.' }
$panel = & $binary $fixture --panel | ConvertFrom-Json
$expected = '7,8,9,10,11,12,13,14,1,2,3,4,5,6'
if ($LASTEXITCODE -or $panel.panelCount -ne 14 -or ($panel.icons.id -join ',') -ne $expected -or
    (($all.icons | Where-Object panel).id -join ',') -ne $expected) {
    throw "Expected panel IDs $expected, got $($panel.icons.id -join ',')"
}
if (($panel.icons | Where-Object id -eq 1).name -ne "工具 `"A`"\B`t🌐" -or
    ($panel.icons.group | Select-Object -Unique) -join ',' -ne '工具,系统,常用') {
    throw 'JSON lost Unicode, escapes, or group order.'
}
Write-Output 'PASS CLI JSON preserves names, membership and group order'

# Run the Release command in an isolated portable folder. Never pass control commands
# to the desktop instance, and never print the user's tray contents in CI logs.
if ($Executable) {
    $sandbox = Join-Path $output ([Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $sandbox | Out-Null
    $program = Join-Path $sandbox 'TrayGroups.exe'
    $ini = Join-Path $sandbox 'groups.yml'
    Copy-Item -LiteralPath $Executable -Destination $program
    Copy-Item -LiteralPath $fixture -Destination $ini
    $before = (Get-FileHash -LiteralPath $ini).Hash
    foreach ($mode in @('--list', '--panel', '--form capture schema', '--form panel schema', '--form panel show', '--form capture set --dry-run interval_minutes=15')) {
        $run = [Diagnostics.ProcessStartInfo]::new()
        $run.FileName = $program
        $run.Arguments = $mode
        $run.UseShellExecute = $false
        $run.CreateNoWindow = $true
        $run.WindowStyle = 'Hidden'
        $run.RedirectStandardOutput = $true
        $child = [Diagnostics.Process]::Start($run)
        $text = $child.StandardOutput.ReadToEndAsync()
        if (-not $child.WaitForExit(15000)) {
            $child.Kill()
            throw "$mode did not exit."
        }
        if ($child.ExitCode -ne 0 -or -not $text.Result) { throw "$mode did not return JSON." }
        $child.Dispose()
        $report = $text.Result | ConvertFrom-Json
        $expectedCount = if ($mode -eq '--list') { $report.total } else { $report.panelCount }
        if ($mode -eq '--form capture schema') {
            if ($report.Count -ne 3 -or $report[0].max -ne 1440) { throw 'Invalid capture schema' }
            if ($report[1].control -ne 'folder' -or $report[2].presets -notcontains 'HH-mm-ss') { throw 'Capture hints missing' }
        } elseif ($mode -eq '--form panel schema') {
            if ($report[0].control -ne 'slider' -or $report[4].requiresFeature -ne 'capture') { throw 'Panel hints missing' }
        } elseif ($mode -eq '--form panel show') {
            if ($report.width -ne 420 -or !$report.show_names) { throw 'Invalid panel defaults' }
        } elseif ($mode -like '--form capture set*') {
            if ($report.interval_minutes -ne 15) { throw 'Invalid dry run' }
        } elseif ($null -eq $expectedCount -or $report.icons.Count -ne $expectedCount -or
            @($report.icons | Where-Object panel).Count -ne $report.panelCount) {
            throw "$mode reported inconsistent counts."
        }
        if ((Get-FileHash -LiteralPath $ini).Hash -ne $before -or
            @(Get-ChildItem -LiteralPath $sandbox -Force).Count -ne 2) {
            throw "$mode modified the portable folder."
        }
        Write-Output "PASS production $mode emits JSON and leaves portable files alone"
    }
    # Windows may briefly retain the image after process exit.
    for ($attempt = 0; ; ++$attempt) {
        try { Remove-Item -LiteralPath $program -ErrorAction Stop; break }
        catch { if ($attempt -ge 10) {throw}; Start-Sleep -Milliseconds 100 }
    }
    Remove-Item -LiteralPath $ini
    Remove-Item -LiteralPath $sandbox
}
