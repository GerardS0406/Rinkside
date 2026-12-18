"""Exercise two packaged Apple Silicon clients. No account or external server required."""

import argparse
import csv
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
PAD = re.compile(r'\[netplay\] frame (\d+) pads ([0-9a-f]+)/([0-9a-f]+)')
ACK = re.compile(r'\[netplay\] frame (\d+) peer ack (\d+)')


def digests(folder):
    path = next(folder.glob('probe_digest_*.csv'), None)
    if not path:
        return []
    with path.open() as stream:
        return [row for row in csv.DictReader(stream) if row.get('live')]


def compare(work, live_ticks):
    host, guest = (digests(work / side) for side in ('host', 'guest'))
    # Each machine can spend a different number of ticks loading. Align on
    # the first puck drop, then check every step, including stoppages.
    def from_drop(rows):
        return rows[next((i for i, x in enumerate(rows) if x['live'] == '1'), len(rows)):]
    live = 0
    for a, b in zip(from_drop(host), from_drop(guest)):
        for key in ('live', 'puck', 'home', 'away', 'goalies', 'state', 'all'):
            if a[key] != b[key]:
                raise RuntimeError(f"Simulation mismatch at tick {a['index']} in {key} "
                                   f"({a[key]} vs {b[key]})")
        live += int(a['live'])
        if live >= live_ticks:
            return True
    return False


def run(args):
    work = Path(tempfile.mkdtemp(prefix='metal-netplay-', dir=ROOT / 'out'))
    print(f'Logs and profiles in {work}', flush=True)
    executable = args.app.resolve() / 'Contents/MacOS/RinkSide'
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    clients = []
    logs = []

    def wait_for(condition, description, seconds=120):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if any('[netplay] DESYNC' in log.read_text(errors='replace') for log in logs):
                raise RuntimeError('Direct Play detected a simulation mismatch. Compare both game logs.')
            if any(c.poll() is not None for c in clients):
                raise RuntimeError('A game exited before ' + description)
            if condition():
                return
            time.sleep(0.25)
        raise TimeoutError(description)

    def press(player, command):
        pad = clients[player].stdin
        pad.write((command + '\n').encode())
        pad.flush()

    def acknowledgements():
        for log in logs:
            frames = ACK.findall(log.read_text(errors='replace'))
            if not frames or min(map(int, frames[-1])) < 1190:
                return False
        return True

    def inputs():
        a, b = [PAD.findall(log.read_text(errors='replace')) for log in logs]
        if a != b:
            return False
        return any(p1 == '0010' for _, p1, _ in a) and any(p2 == '0008' for _, _, p2 in a)

    try:
        for side, role in [('host', 'host'), ('guest', 'join:127.0.0.1')]:
            folder = work / side
            (folder / 'user').mkdir(parents=True)
            (folder / 'user/language.txt').write_text('0\n')
            env = {k: v for k, v in os.environ.items()
                   if not k.startswith(('NHL_NETPLAY', 'NHL_ONLINE', 'NHL_DEV_BENCHSEED'))}
            env.update(RINKSIDE_GAME=str(args.game.resolve()), RINKSIDE_PROFILE=str(folder),
                       NHL_NETPLAY=role, NHL_NETPLAY_PORT=port, NHL_NETPLAY_HASH_EVERY='0',
                       NHL_NETPLAY_TRACE_INPUT='1', NHL_NETPLAY_DIGEST='1', NHL_VPAD_STDIN='1',
                       SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='1')
            logs.append(folder / 'game.log')
            with logs[-1].open('wb') as log:
                clients.append(subprocess.Popen([executable], env=env, cwd=folder,
                                                stdin=subprocess.PIPE, stdout=log,
                                                stderr=subprocess.STDOUT))
        wait_for(acknowledgements, 'both clients to acknowledge frame 1200', 200)
        press(0, 'start')
        if args.live_ticks:
            # English first run, default Skill Stick, skip tutorial, Play Now.
            # Let the team picker settle between changes before choosing sides.
            for delay, player, key in ([(2, 0, 'a')] * 5 + [(3, 0, 'a'), (2, 0, 'a'),
                    (3, 0, 'up'), (1.5, 0, 'up'), (1.5, 0, 'up'), (1.5, 0, 'left'),
                    (1, 1, 'right'), (2, 0, 'a'), (1, 1, 'a'), (1.6, 0, 'a'),
                    (1, 1, 'a'), (1.8, 0, 'a')]):
                time.sleep(delay)
                press(player, key)
        else:
            time.sleep(1)
            press(1, 'right')
        wait_for(inputs, 'matching P1 Start and P2 Right inputs', 12)
        print('Both peers applied host and guest input on the same frames.', flush=True)
        if args.live_ticks:
            time.sleep(20)
            for _ in range(25):
                if all('[dev-bench] first A tick' in log.read_text(errors='replace') for log in logs):
                    break
                press(0, 'start')
                time.sleep(3)
            else:
                raise TimeoutError('Play Now did not start. Check game data and menu timing.')
            time.sleep(5)
            for _ in range(6):
                press(0, 'a')
                press(1, 'a')
                time.sleep(1.6)
            wait_for(lambda: compare(work, min(60, args.live_ticks)), 'first puck drop')
            for player, key in [(1, 'a'), (0, 'rt'), (0, 'a'), (1, 'rt')]:
                press(player, key)
                time.sleep(.5)
            wait_for(lambda: compare(work, args.live_ticks), 'matching live ticks', args.live_ticks / 5 + 180)
            wait_for(lambda: all('live tick 1 confirmed' in log.read_text(errors='replace')
                                 for log in logs), 'both peers to confirm the puck-drop hash', 8)
            print(f'Matched {args.live_ticks} live simulation ticks and verified peer checks.')
        for log in logs:
            if re.search(r'\[netplay\].*(timed out|left the session|DESYNC)', log.read_text(errors='replace')):
                raise RuntimeError(f'Lost sync or connection. See {log}')
    finally:
        for client in clients:
            if client.poll() is None:
                try:
                    client.stdin.write(b'quit\n')
                    client.stdin.flush()
                except BrokenPipeError:
                    pass
        for client in clients:
            try:
                client.wait(timeout=15)
            except subprocess.TimeoutExpired:
                client.kill()
                client.wait()
    if any(c.returncode != 0 for c in clients):
        raise RuntimeError('A client did not shut down cleanly.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, default=ROOT / 'out/macos/RinkSide.app')
    parser.add_argument('--game', type=Path, default=ROOT / 'out/game')
    parser.add_argument('--live-ticks', type=int, default=0,
                        help='Play a fresh 32-team game and compare this many live simulation steps')
    args = parser.parse_args()
    if args.live_ticks < 0:
        parser.error('--live-ticks must be nonnegative')
    run(args)
