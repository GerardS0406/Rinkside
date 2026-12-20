# Resolve before Start-Process switches to the build directory.
$game = if ($env:NHL_GAME_ROOT) { $env:NHL_GAME_ROOT } else { "$PSScriptRoot\..\..\out\game" }
'--game_data_root "{0}"' -f $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($game)
