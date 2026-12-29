# Offline skater overalls

This branch changes the displayed overall and the value the game calculates when a skater's attributes change. The attributes, movement and puck physics stay the same. Online sessions use the stock calculation. For a stock offline comparison set `NHL_SKATER_OVR=0` **and load the original roster**. A saved roster carries its own cached overalls.

## Calculation

[skater_overall.cpp](../../shared/gameplay/skater_overall.cpp) wraps `sub_82A61210`. The game selects the attribute slots and computes weighted sums using its existing `worth2.brk`. Only forward table 9 and defense table 6 get a revised overall. The game files stay unchanged.

| Position | Shooting | Hands | Offensive awareness | Skating | Physical | Defense |
|---|---:|---:|---:|---:|---:|---:|
| Forward | 20% | 18% | 20% | 20% | 8% | 14% |
| Defense | 8% | 14% | 12% | 14% | 10% | 42% |

The hook on `sub_82A5D530` records the six calls in order. It checks the return address, table, range column and category offset. Each invocation has its own frame on the calling thread. A missing component or invalid weight leaves the game's result intact. Goalies keep all three stock components.

Forward hands and offensive awareness use 31–94. Defense hands use 40–94. Both positions use 40–93 for skating. Each component scores the weighted sum relative to its range on a scale of 1,000. The normal limit is 999, including at the exact upper bound. Only hands above 94 and skating above 93 retain extra points. The comparison uses the unrounded sum. A weighted skating average of 94 earns 1,018. Hands at 95 earn 1,015 for forwards and 1,018 for defensemen. Offensive awareness stays capped.

The weighted total is divided by 100 for the game's tenths result. The card displays the integer part, from 36 through 99. The individual category displays stop at 99.

## Test with an existing Roster Suite export

Use a dedicated offline user folder containing a test profile. Keep the original export and use the stock game data matching its base. The helper reads Roster Suite's Python modules and the export's `review.json`. It writes a new file and refuses to overwrite an existing one.

```powershell
python tools/content/skater_overall_save.py $suite $game $export out/skater-test/RosterFile
python tools/content/roster_xbox.py install out/skater-test/RosterFile $profile --name "Skater OVR"
```

The helper updates only the cached skater overalls for NHL, AHL, OHL, QMJHL, WHL, PWHL and the export's matched college prospects. It preserves all other records, including player ratings, goalie overalls, contracts, rights and lines. The runtime formula applies to offline skater calculations, including edits. Avoid installing this test save in a shared online profile.

Use the Play Now rig with a profile that has completed first-run setup and a dedicated copy of the executable. The rig starts from a copy of the profile. Pick a fresh run name and leave online mode off.

```powershell
$tag = 'skater-ovr-' + (Get-Date -Format yyyyMMddHHmmss)
$run = Join-Path (Get-Location) "out/bench/$tag"
$env:NHL_HEADLESS = '1'
$env:NHL_SCHEDULE_OFFLINE = '1'
$env:NHL_SKATER_OVR_TRACE = '1'
$env:NHL_ROSTER_UPGRADE_DUMP = $run
powershell -ExecutionPolicy Bypass -File tools/e2e/bench_playnow.ps1 -GameRoot $game -Exe $exe -Profile $profile -Seconds 12 -Shots 2 -FpsCap 60 -Tag $tag
python tools/tests/verify_skater_ovr.py $run out/skater-test/RosterFile
```

The run folder holds the roster loaded by the game, a log, gameplay screenshots and a simulation digest. The verifier checks the actual roster, live gameplay, and integer scores from both skater tables including both overflow paths. Clear the trace and dump variables after testing. They produce large files.
