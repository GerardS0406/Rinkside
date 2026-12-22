"""Exercise the packaged Mac chat using a virtual controller and in-memory echo.

Check for an unresponsive shortcut, dropped navigation, missing echo, stuck
input capture or failure to exit. No account, socket or server is needed.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time


def check(app, game):
    subprocess.run(["codesign", "--verify", "--deep", "--strict", app], check=True)
    root = Path(__file__).resolve().parents[2] / "out/evidence"
    root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="social-", dir=root))
    print("Test profile and log in", work, flush=True)
    (work / "user").mkdir()
    (work / "user/language.txt").write_text("0\n")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NHL_", "RINKSIDE_"))}
    env.update(RINKSIDE_PROFILE=str(work), RINKSIDE_GAME=str(game), NHL_VPAD_STDIN="1",
               NHL_CHAT_ECHO="1", NHL_CHAT_ECHO_LOG="1", SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS="1")
    log = work / "social.log"
    with log.open("wb") as out, subprocess.Popen(
        [app / "Contents/MacOS/RinkSide"], env=env, cwd=work,
        stdin=subprocess.PIPE, stdout=out, stderr=subprocess.STDOUT,
    ) as client:
        def until(marker, timeout=12):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if marker in log.read_text(errors="replace"):
                    return
                if client.poll() is not None:
                    raise RuntimeError(f"Exited before {marker}")
                time.sleep(0.2)
            raise TimeoutError(marker)

        def press(*buttons):
            client.stdin.write(("\n".join(buttons) + "\n").encode())
            client.stdin.flush()

        try:
            until("IssueSwap #300 ", 150)
            press("chat")
            until("[social] panel=3")
            # Choose H, erase it, then type HI and send with Menu.
            press("down", *["right"] * 5, "a", "x", "a", "up", "right", "right", "a", "start")
            until("[chat] echo shown 4849")
            press("b")
            until("[social] panel=0")
        finally:
            if client.poll() is None:
                press("quit")
                try:
                    client.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    client.terminate()
                    raise
        if client.returncode:
            raise RuntimeError(f"Game exited with {client.returncode}")
    print("Controller chat opened, edited, sent, received and closed successfully.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True)
    args = parser.parse_args()
    check(args.app.resolve(), args.game.resolve())
