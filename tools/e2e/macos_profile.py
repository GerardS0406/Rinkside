"""Create a named player offline and check for duplicate saves on a second launch."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]


def launch(app, game, work, first):
    label = "setup" if first else "reload"
    log = work / f"{label}.log"
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NHL_", "RINKSIDE_", "REX_"))}
    # Same immutable account ID, different display name, no network session.
    env.update(RINKSIDE_GAME=str(game), RINKSIDE_PROFILE=str(work),
               NHL_PROFILE_ID="SaveCheck", NHL_PROFILE_NAME="PlayerTest" if first else "Renamed",
               NHL_VPAD_STDIN="1", SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS="1",
               REX_SCREENSHOT="1800,2700")
    with log.open("wb") as out, subprocess.Popen(
        [app / "Contents/MacOS/RinkSide"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=out, stderr=subprocess.STDOUT,
    ) as client:
        def wait_for(marker):
            deadline = time.monotonic() + 120
            while time.monotonic() < deadline:
                if client.poll() is not None:
                    raise RuntimeError(f"Early exit, see {log}")
                if marker in log.read_text(errors="replace"):
                    return
                time.sleep(0.2)
            raise TimeoutError(f"Missing {marker} in {log}")

        def press(button, delay=0.5):
            client.stdin.write((button + "\n").encode())
            client.stdin.flush()
            time.sleep(delay)

        try:
            wait_for("IssueSwap #720 ")
            press("start", 2.5)
            press("start")
            # Metal may present fewer frames than the guest submits.
            wait_for("Screenshot: guest_output_1800.ppm")
            if first:
                # Hardcore, Simulation, Hybrid, Calgary.
                for keys in ("right a", "a", "right a", "right right right a"):
                    for button in keys.split():
                        press(button, 2 if button == "a" else 0.5)
            else:
                # Customize > Settings > Controller Settings.
                for button in "down down down a up a down down a".split():
                    press(button, 1.25 if button == "a" else 0.5)
            wait_for("Screenshot: guest_output_2700.ppm")
            for n in (1800, 2700):
                (work / f"guest_output_{n}.ppm").rename(work / f"{label}-{n}.ppm")
            press("quit", 0)
            if client.wait(timeout=20):
                raise RuntimeError(f"Shutdown failed, see {log}")
        finally:
            if client.poll() is None:
                client.kill()
                client.wait()


def check(app, game):
    root = ROOT / "out/evidence"
    root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="profile-", dir=root))
    print("Logs, frames and disposable profile in", work, flush=True)
    user = work / "user"
    user.mkdir()
    (user / "language.txt").write_text("0\n")
    for first in (True, False):
        launch(app, game, work, first)
        saves = list(user.glob("*/454109EC/00000001/PROFILE *"))
        if len(saves) != 1 or saves[0].parents[2].name != "E00000001B7791F0":
            raise RuntimeError(f"Expected one SaveCheck profile, found {saves}")
        package = saves[0]
        header = package.parents[1] / "Headers/00000001" / (package.name + ".header")
        if not (package / package.name).stat().st_size or not header.stat().st_size:
            raise RuntimeError(f"Incomplete save at {package}")
        print("Saved" if first else "Reopened", package.name, flush=True)
    print("One profile after restart. Inspect reload-1800.ppm for Calgary and reload-2700.ppm for Hybrid.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, default=ROOT / "out/macos/RinkSide.app")
    parser.add_argument("--game", type=Path, default=ROOT / "out/game")
    args = parser.parse_args()
    check(args.app.resolve(), args.game.resolve())
