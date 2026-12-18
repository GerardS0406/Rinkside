# Apple Silicon offline client

This experimental build translates the supported NHL Legacy Xbox 360 executable to
ARM64 and renders through Metal. It uses a small Finder launcher and the same
RinkSide offline league, player type, career, language, mod and camera code as
the PC client. The port is intended for local builds.

The Mac bundle carries the same numbered logo resources as the Windows client.
Core Graphics decodes and scales the artwork. RinkSide's shared frontend code
generates the boot splash, PRESS START title, menu and broadcast graphics and
hides the EA intro. The game uses a local cache under `cache/generated` in
its profile. Source files in the installation stay unchanged. The shared
arena code redraws board, ice and other arena textures as the game opens them.

## Build

Use a dedicated checkout on Apple Silicon with Xcode, CMake 3.25 or newer, Ninja,
Git and Python 3. The deployment target is macOS 15. The SDK and compiler must
support C++23. The SDK builds its own SDL and audio dependencies.

1. Use your own supported disc and an existing extracted RinkSide installation.
   Its game folder should contain `default.xex`, the original archives and
   `_compiled/db/nhlng.db`. Keep game data outside the checkout. From the repository
   root, link that folder into the ignored build directory.

   ```bash
   mkdir -p out
   ln -s "/absolute/path/to/game" out/game
   ```

2. Set `METAL_TOOLS` to a directory with these local build dependencies. Use ARM64
   or universal libraries. The converter's headers and library should match.

   | Path under METAL_TOOLS | Source |
   |---|---|
   | `converter/include/metal_irconverter.h` and companion headers | Apple Metal Shader Converter |
   | `converter/lib/libmetalirconverter.dylib` | Apple Metal Shader Converter |
   | `dxc/dxc/Support/WinAdapter.h` | DirectXShaderCompiler include tree |
   | `lib/libdxilconv.dylib` | DirectXShaderCompiler's macOS dxilconv target |

3. Pick an empty path for the SDK. The setup script checks out the
   [Metal revision](https://github.com/rexglue/rexglue-sdk/commit/f5a34069d3f0daeb2c7fa5a075a1e0a361ede149)
   from [ReXGlue PR 634](https://github.com/rexglue/rexglue-sdk/pull/634),
   initializes its submodules and applies the two Mac patches. Keep the checkout
   separate from the Windows SDK.

   ```bash
   export METAL_TOOLS="/absolute/path/to/metal"
   export REXSDK_DIR="$PWD/out/rexglue-metal"
   tools/build/macos/prepare-sdk.sh
   tools/build/macos/build.sh
   open out/macos/RinkSide.app
   ```

   The first build generates hundreds of C++ files. Use `NHL_BUILD_JOBS=4` to
   limit compiler parallelism. Subsequent builds reuse the SDK and generated
   sources. The app is signed locally with an ad hoc signature. Never upload
   the app, a disc image, generated sources, converter libraries or player data.

## Play

Place the app next to `game/` or `RinkSide Library/NHL Legacy/game/`, or pick
the game directory when prompted. Hold Option during launch to choose a different
installation. The launcher verifies the same executable hash as the build script.
It stores saves, logs, settings and shader caches under
`~/Library/Application Support/RinkSide Mac/`. Deleting just `user/language.txt`
brings back the language picker.

SDL uses connected gamepads first. With no controller attached, focus the game
window and use the keyboard.

| Keys | Controller |
|---|---|
| WASD and IJKL | Left and right sticks |
| C and M | Left and right stick clicks |
| Arrow keys | D-pad |
| Space, F or Escape, Shift, R or Y | A, B, X, Y respectively |
| Q and E | Left and right bumpers |
| 1 and 3 | Left and right triggers |
| Return and Tab | Start and Back |

## Data and feature coverage

The game opens files through read-only host mounts. Enabled local mod folders
take priority in reverse load order, then the installed `_mods` pack, then
`_compiled`. Directory contents merge by filename. The guest cache has its
own writable directory. The league switch uses `_mods/db/teams32.txt` and
`_mods/db/nhlng.db`. Use a matched roster and art pack. A stock installation
leaves the game in its 30-team mode.

The Mac target is offline. It does not join Windows sessions. Cross-platform
play still requires porting the network client, authentication and match
synchronization, then testing a full match against the matching Windows build.
The port does not include the Windows F1 overlay, the installer,
automatic updates, save migration or arbitrary mod writes to guest memory.
Online options may still appear in the original menus. Leave existing saves
in their original profile. Test franchise play with a new save.

## Verification

Run `python3 tools/e2e/macos_smoke.py` from the checkout. It checks code signing
and ARM64 slices, launches the packaged client, presses A through an SDL virtual
controller, checks the saved language and distinct 720p Metal frames, then exits.
It also checks the generated splash, title and intro files for stock artwork.
The script prints the directory under `out/` containing the log, PPM frames and
isolated profile. To check another installation or app, pass `--game` or `--app`.
The executable also accepts `RINKSIDE_GAME` and `RINKSIDE_PROFILE` in its environment.

Visually check the RinkSide logo on the initial clouds and at PRESS START.
For a gameplay check, open Play → Play Now. With the 32-team pack select Vegas
away at Minnesota. Advance through jerseys, inspect the lineups and press Start.
Confirm the faceoff, clock progression, team textures and audio. Press Return
to test pause, then close the client and reopen the same profile.

## Implementation

The top-level CMake project selects [the Mac configuration](../tools/build/macos/configure.cmake)
on Apple hosts. The Mac manifest shares the function map and adds Metal SDK
switch-table and job/replay corrections. A registration table keeps the same
call order without compiling a single function with thousands of call sites.
The local compatibility headers adapt ReXGlue's newer hook and logging API.
The Metal patch handles module staging, render target resolves, readback and
audio buffering. A second SDK patch merges read-only host directories without
copying the game tree. The read-only rendering mount can supply same-size
replacements to both file reads and mapped views for the arena art.
