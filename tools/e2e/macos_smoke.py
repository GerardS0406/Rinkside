"""Boot the packaged Metal client with a fresh profile and select a language."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]


def check_menu(work, captures, mode):
    # Sample the player, avoiding the moving EA Trax ticker, buttons and messages.
    # At 60 Hz these captures are 3 s apart. Paint moves between frames and a
    # different skater occupies a substantial part of the image every 12 s.
    samples = []
    for path in captures:
        pixels = path.read_bytes().split(b'\n', 3)[3]
        samples.append(b''.join(pixels[3840*y + 445*3:3840*y + 950*3:12] for y in range(70, 560, 4)))
    motion = [sum(abs(x - y) > 25 for x, y in zip(a, b)) / len(a) for a, b in zip(samples, samples[1:])]
    result = '\n'.join(f'{p.name} {delta:.4f}' for p, delta in zip(captures[1:], motion))
    (work / 'menu-motion.txt').write_text(result + '\n')
    if mode == 'animated':
        if max(motion) < 0.1 or sum(delta > 0.005 for delta in motion) < 3:
            raise RuntimeError(f'Expected paint motion and a player change. See {work}')
    elif max(motion) > 0.005:
        raise RuntimeError(f'Player changed with animation disabled. See {work}')


def smoke(app, game, menu=None):
    executable = app / 'Contents/MacOS/RinkSide'
    subprocess.run(['codesign', '--verify', '--deep', '--strict', app], check=True)
    for binary in (executable, executable.with_name('nhllegacy')):
        subprocess.run(['lipo', '-verify_arch', 'arm64', binary], check=True)
    work = Path(tempfile.mkdtemp(prefix='metal-smoke-', dir=ROOT / 'out'))
    print(f'Captures, profile and log in {work}', flush=True)
    env = dict(os.environ, RINKSIDE_PROFILE=str(work), RINKSIDE_GAME=str(game),
               NHL_VPAD_STDIN='1', NHL_TEST_SPECTATE_UI='1', SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='1',
               REX_SCREENSHOT='360,540,720,900,1080,1260,1440')
    captures = []
    if menu:
        env.update(NHL_APT_TRACE='1', NHL_MENU_PLAYERS='1' if menu == 'animated' else '0',
                   REX_SCREENSHOT=','.join(map(str, range(360, 14401, 180))))
    log = work / 'client.log'
    with log.open('wb') as stream, subprocess.Popen(
        [executable], env=env, cwd=work, stdin=subprocess.PIPE,
        stdout=stream, stderr=subprocess.STDOUT
    ) as client:
        try:
            deadline = time.monotonic() + (240 if menu else 120)
            menu_start = None
            next_press = time.monotonic() + 3
            while time.monotonic() < deadline:
                if client.poll() is not None:
                    raise RuntimeError(f'Client exited early ({client.returncode}). See {log}')
                selected = (work / 'user/language.txt').is_file()
                if selected and menu:
                    if menu_start is None:
                        trace = log.read_text(errors='replace')
                        # The menu movie starts underneath the tutorial prompt.
                        # Wait for that final screen to pop before sampling it.
                        background = trace.partition('NHLMainMenuBackground::Init()')[2]
                        if 'Screen Stack = game/screens/blank\n' in background:
                            menu_start = set(work.glob('guest_output_*.ppm'))
                        elif time.monotonic() >= next_press:
                            setup = 'hospitalitySettings/SelectExperience' in trace
                            client.stdin.write(b'a\n' if setup else b'start\n')
                            client.stdin.flush()
                            next_press = time.monotonic() + 2
                    else:
                        # Skip the entry transition and wait for complete captures.
                        paths = set(work.glob('guest_output_*.ppm')) - menu_start
                        captures = sorted(paths, key=lambda p: int(p.stem.split('_')[-1]))[2:]
                        if len(captures) >= 7 and captures[-1].stat().st_size >= 1280 * 720 * 3:
                            break
                elif selected and (work / 'guest_output_1440.ppm').is_file():
                    break
                if not selected and time.monotonic() >= next_press:
                    client.stdin.write(b'a\n')
                    client.stdin.flush()
                    next_press = time.monotonic() + 1
                time.sleep(0.2)
            else:
                raise TimeoutError(f'Timed out waiting for language selection and Metal captures. See {log}')
            client.stdin.write(b'quit\n')
            client.stdin.flush()
            if client.wait(timeout=20) != 0:
                raise RuntimeError(f'Client shutdown failed. See {log}')
        finally:
            if client.poll() is None:
                client.kill()
                client.wait()

    report = log.read_text(errors='replace')
    markers = ['rexgpu-xenos-metal', '[macOS] Mounted', '[macOS] Spectator state verified',
               '[language] remembered', 'IssueSwap #']
    if (game / '_mods/db/teams32.txt').exists():
        markers.append('[gmc32] the roster has 32 NHL teams')
    for marker in markers:
        if marker not in report:
            raise RuntimeError(f'Missing {marker} in {log}')
    # Title graphics are generated locally from the same templates and branding
    # resources as Windows. A boot to the stock EA artwork is a regression.
    generated = work / 'cache/generated'
    for relative in ('rendering/boot/texlib_0.rx2', 'rendering/boot/texlib_1.rx2',
                     'rendering/boot/texlib_5.rx2', 'rendering/boot/texlib_6.rx2',
                     'fe/ion/game/screens/bootflow/03_pressstart.big',
                     'fe/ion/artassets/pressstart/pressstartlogo.big',
                     'fe/ion/external/ion_sports07/fw/main.big',
                     'fe/movies/ntsc/ealogo.vp6'):
        if f'[branding] {relative} left to a mod' in report:
            continue
        replacement = generated / relative
        if not replacement.is_file() or replacement.read_bytes() == (game / '_compiled' / relative).read_bytes():
            raise RuntimeError(f'Missing RinkSide replacement for {relative}. See {log}')
    frames = set()
    for capture in work.glob('guest_output_*.ppm'):
        with capture.open('rb') as image:
            if (image.readline(), image.readline(), image.readline()) != (b'P6\n', b'1280 720\n', b'255\n'):
                raise ValueError(f'Unexpected Metal frame format in {capture}')
            pixels = image.read()
            if len(pixels) != 1280 * 720 * 3:
                raise ValueError(f'Incomplete frame in {capture}')
            if len(set(pixels[::101])) > 16:
                frames.add(pixels[::101])
    if len(frames) < 2:
        raise RuntimeError('Expected at least two distinct nonblank Metal frames')
    if menu:
        if env.get('RINKSIDE_MAC_DIRECT') == 'Metal4' and 'Live Metal4 Direct ready' not in report:
            raise RuntimeError(f'Metal 4 Direct did not start. See {log}')
        if ('[menu-players] decoding from frame' in report) != (menu == 'animated'):
            raise RuntimeError(f'Unexpected menu decoder state. See {log}')
        check_menu(work, captures, menu)
    print(f'Passed with {len(frames)} distinct 1280x720 frames and a saved language.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, default=ROOT / 'out/macos/RinkSide.app')
    parser.add_argument('--game', type=Path, default=ROOT / 'out/game')
    parser.add_argument('--menu', choices=('animated', 'still'), help='Also verify the main menu in rendered frames')
    args = parser.parse_args()
    smoke(args.app.resolve(), args.game.resolve(), args.menu)
