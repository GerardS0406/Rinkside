# Resolve a local test installation before creating any database or starting a server.
param([string]$PgBin = $env:PG_BIN)
$ErrorActionPreference = "Stop"
if (-not $PgBin) {
    $initdb = Get-Command initdb.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $initdb) { throw "Pass -PgBin, set PG_BIN, or add the PostgreSQL bin directory to PATH." }
    $PgBin = Split-Path -Parent $initdb.Source
}
if (-not (Test-Path -LiteralPath (Join-Path $PgBin "initdb.exe") -PathType Leaf)) {
    throw "No initdb.exe in $PgBin. Pass -PgBin with your PostgreSQL bin directory."
}
(Resolve-Path -LiteralPath $PgBin).Path
