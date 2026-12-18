# Share one lock across checkouts, including rigs that run without Rig.psm1.
if ($env:RINKSIDE_RIG_LOCK) { return $env:RINKSIDE_RIG_LOCK }
Join-Path ([IO.Path]::GetTempPath()) "RinkSide-game-run.lock"
