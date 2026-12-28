"""Run a capped, offline CPU vs CPU camera test with an isolated Mac profile."""
import argparse
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import tempfile
import time


def summarize(log):
    text = log.read_text(errors='replace')
    frames = [(int(n), int(live), int(us)) for n, live, us in
              re.findall(r'MacFrame (\d+) live=(\d+) .*?total=(\d+)', text)]
    start = next(i for i, frame in enumerate(frames) if frame[1])
    frames = frames[start:]
    if any(f'first faceoff team {n}: no humans' not in text for n in (0, 1)):
        raise ValueError('Controller assigned to a team')
    if 'Render frame cap 120 fps' not in text or 'guest output 1280x720' not in text:
        raise ValueError('Expected 720p and a 120 FPS limit')
    if any(re.search(r'missed=[1-9]|bad=[1-9]|ok=0|#(?!1 )\d+ shown=0', line)
           for line in text.splitlines() if line.startswith('IssueSwap #')):
        raise ValueError('Rendering error in ' + str(log))
    waits = [(int(n), int(us)) for n, us in re.findall(r'DirectTime (\d+) .*?pipeline=(\d+)', text)
             if int(n) >= frames[0][0] - 3]
    summary = [f'{log.name} at 720p, 120 FPS cap. Both teams have no humans.']
    for label, group in [('whole sample', frames), ('live', [f for f in frames if f[1]]),
                         ('stoppages', [f for f in frames if not f[1]])]:
        times = sorted(us for _, _, us in group)
        if not times:
            summary.append(f'{label} not observed')
            continue
        summary.append(f'{label}  {len(times)} frames  {1e6 / statistics.mean(times):.1f} FPS  '
                       f'p99 {times[int(.99 * len(times))] / 1000:.1f} ms  '
                       f'worst {times[-1] / 1000:.1f} ms  '
                       f'{sum(us > 50000 for us in times)} over 50 ms')
    if waits:
        summary.append(f'Pipeline waits total {sum(t for _, t in waits) / 1000:.1f} ms, '
                       f'longest {max(t for _, t in waits) / 1000:.1f} ms')
    summary.append('Transitions between live play and stoppages ' +
                   str(sum(a[1] != b[1] for a, b in zip(frames, frames[1:]))))
    report = '\n'.join(summary) + '\n'
    log.with_suffix('.txt').write_text(report)
    print(report, flush=True)


def play(client, log, seconds):
    def seen(key):
        if client.poll() is not None:
            raise RuntimeError(f'Game exited unexpectedly, see {log}')
        text = log.read_text(errors='replace')
        if 'Direct could not start' in text:
            raise RuntimeError('KosmicKrisp unavailable')
        return key in text

    def wait(key, timeout, button=None, interval=0.3):
        deadline = time.monotonic() + timeout
        while not seen(key):
            if time.monotonic() >= deadline:
                raise RuntimeError(f'Timed out waiting for {key}, see {log}')
            if button:
                press(button)
            time.sleep(interval)

    def press(button):
        client.stdin.write((button + '\n').encode())
        client.stdin.flush()

    wait('MacFrame 2880 ', 255)
    press('start')
    time.sleep(2.5)
    press('start')
    time.sleep(7)
    wait('team-for-side native first called', 65, 'a', 2.3)
    # Always move to Away, then one slot right to the neutral position.
    for delay, key in [(8, 'left'), (.9, 'left'), (.9, 'right'), (1.2, 'a')]:
        time.sleep(delay)
        press(key)
    time.sleep(1.8)
    if seen('team-for-side setter first called'):
        raise RuntimeError('Skipped the no-side prompt')
    press('up')
    time.sleep(.7)
    press('a')
    wait('team-for-side setter first called', 15)
    time.sleep(2.6)
    wait('[chat] match on (loading screen)', 70, 'a', 2.6)
    wait('loading hub ', 150)
    wait('loading hub left', 50, 'start', 2.5)
    time.sleep(2)
    wait('live=1 ', 110, 'a', 4)
    for team in (0, 1):
        wait(f'first faceoff team {team}: no humans', 5)
    print('Confirmed CPU vs CPU', flush=True)
    try:
        client.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        return
    raise RuntimeError('Game exited during the sample')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', required=True, type=Path)
    parser.add_argument('--game', required=True, type=Path)
    parser.add_argument('--user', required=True, type=Path, help='User folder with first-run prompts completed')
    parser.add_argument('--seconds', type=int, default=70)
    parser.add_argument('--mode', choices=['metal', 'starter', 'baseline'], default='starter')
    parser.add_argument('--repeat', action='store_true')
    args = parser.parse_args()
    if args.seconds < 5:
        parser.error('--seconds must be at least 5')
    game = args.game.resolve(strict=True)
    app = args.app.resolve() / 'Contents'
    if (app / 'Helpers/RinkSide.app').is_dir():
        app = app / 'Helpers/RinkSide.app/Contents'
    profile = Path(tempfile.mkdtemp(prefix='rinkside-camera-'))
    print(profile, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(('NHL_', 'RINKSIDE_', 'REX_', 'XE_METAL_', 'VK_'))}
    env.update(RINKSIDE_GAME=str(game), RINKSIDE_PROFILE=str(profile), NHL_VPAD_STDIN='1',
               RINKSIDE_METAL_SHADER_DIR=str(game / '_compiled/shaders'), RINKSIDE_FRAME_TIMES='1',
               SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='1', NHL_PROFILE_NAME='PlayerTest', NHL_PROFILE_ID='SaveCheck',
               RINKSIDE_DISPLAY_MODE='0', RINKSIDE_WINDOW_WIDTH='1280', RINKSIDE_FPS_CAP='120',
               XE_METAL_DISPLAY_SYNC='0', REX_GPU_RESOLUTION_SCALE_X='1', REX_GPU_RESOLUTION_SCALE_Y='1')
    if args.mode != 'metal':
        env.update(RINKSIDE_MAC_DIRECT='KosmicKrisp', RINKSIDE_DIRECT_TIMES='1', RINKSIDE_DIRECT_RECORD='1',
                   RINKSIDE_DIRECT_WARMUP='0' if args.mode == 'baseline' else '1',
                   VK_DRIVER_FILES=str(app / 'Resources/kosmickrisp.json'), MESA_SHADER_CACHE_DIR=str(profile / 'mesa'))
    for run in range(1 + int(args.repeat)):
        shutil.copytree(args.user, profile / 'user', dirs_exist_ok=True)
        log = profile / f'{args.mode}-{run}.log'
        with log.open('wb') as out, subprocess.Popen(
            [app / 'MacOS/RinkSide'], env=env, cwd=profile, stdin=subprocess.PIPE,
            stdout=out, stderr=subprocess.STDOUT,
        ) as client:
            try:
                play(client, log, args.seconds)
            finally:
                if client.poll() is None:
                    client.stdin.write(b'quit\n')
                    client.stdin.flush()
                    try:
                        client.wait(timeout=45)
                    except subprocess.TimeoutExpired:
                        client.kill()
                        raise
        if client.returncode:
            raise RuntimeError(f'Game exited with {client.returncode}')
        if args.mode != 'metal':
            text = log.read_text(errors='replace')
            if 'Live direct ready 720p' not in text or 'driver KosmicKrisp' not in text:
                raise RuntimeError('Direct path unavailable')
            counts = re.search(r'Direct warmup queued (\d+) pipelines from profile and (\d+) from game files', text)
            if not counts or (run and not int(counts[1])):
                raise RuntimeError('Missing profile warmup on repeat or missing trace')
            if not run and bool(int(counts[2])) != (args.mode == 'starter'):
                raise RuntimeError('Unexpected first-run warmup count')
        summarize(log)


if __name__ == '__main__':
    main()
