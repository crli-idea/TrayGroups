# One release catalog drives compilation, resource IDs, the ZIP and the updater.
$versionHeader = Get-Content -LiteralPath "$PSScriptRoot\common\AppVersion.h" -Raw
$version = [regex]::Match($versionHeader,'TRAYGROUPS_VERSION_TEXT "([\d.]+)"').Groups[1].Value
$packages = foreach ($file in Get-ChildItem "$PSScriptRoot\..\plugins\*\plugin.yml" -File) {
    $id = $file.Directory.Name.ToLowerInvariant()
    $text = (Get-Content -Encoding UTF8 -LiteralPath $file.FullName -Raw).Replace('@version@',$version)
    if ($id -notmatch '^[a-z][a-z0-9_-]{0,47}$' -or !$version -or $text -cnotmatch "(?m)^id: $id\s*$" -or
        $text -cnotmatch "(?m)^entry: $id\.dll\s*$" -or $text -notmatch '(?m)^order: (\d+)\s*$') { throw "Invalid manifest: $file" }
    [pscustomobject]@{ Name=$file.Directory.Name; Id=$id; Order=[int]$Matches[1]; Text=$text }
}
$packages | Sort-Object Order,Id
