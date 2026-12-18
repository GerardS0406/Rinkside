# Restore game-data roots touched by the stick-widen experiment:
# put the original nhlng.db back and remove staged high-index assets.
param([Parameter(Mandatory = $true)][string[]]$GameRoot)
$roots = foreach ($game in $GameRoot) {
    $compiled = Join-Path (Resolve-Path -LiteralPath $game).Path "_compiled"
    if (-not (Test-Path -LiteralPath $compiled -PathType Container)) { throw "Missing $compiled" }
    $compiled
}

foreach ($van in $roots) {
    if (-not (Test-Path -LiteralPath $van)) { continue }
    Write-Output "--- $van ---"
    $db  = Join-Path $van "db\nhlng.db"
    $bak = Join-Path $van "db\nhlng.db.bak_stickexp"
    if (Test-Path -LiteralPath $bak) {
        Copy-Item -LiteralPath $bak -Destination $db -Force
        Remove-Item -LiteralPath $bak -Force
        Write-Output "  restored original db"
    } else {
        Write-Output "  no backup found - db left as-is"
    }
    $staged = @()
    $staged += (Join-Path $van "rendering\playerstick\texlib_200.rx2")
    $staged += (Join-Path $van "fe\ion\artassets\createplayer\sticks\stick200.big")
    foreach ($f in $staged) {
        if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force; Write-Output ("  removed " + (Split-Path $f -Leaf)) }
    }
}
Write-Output "done"
