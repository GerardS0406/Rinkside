"""Check the packaged Metal client's graphics options with disposable offline profiles."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
SWAP = re.compile(r"^\S+ (\d+):(\d+):(\d+\.\d+) .*IssueSwap #(\d+) ", re.MULTILINE)


def run(app, game, work, mode, fps, sync, scaling, scale):
    # Reproduce a 1280 x 720 point window on a Retina display.
    (work / "user").mkdir(parents=True)
    (work / "user/language.txt").write_text("0\n")
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("NHL_", "RINKSIDE_", "REX_", "XE_METAL_"))}
    env.update(RINKSIDE_GAME=str(game), RINKSIDE_PROFILE=str(work), NHL_VPAD_STDIN="1",
               RINKSIDE_DISPLAY_MODE=str(mode), RINKSIDE_WINDOW_WIDTH="1280",
               RINKSIDE_FPS_CAP=str(fps), XE_METAL_DISPLAY_SYNC=str(int(sync)),
               REX_GPU_RESOLUTION_SCALE_X=str(scale),
               REX_GPU_RESOLUTION_SCALE_Y=str(scale))
    if scaling is None:
        scaling = "system"  # Verify Finder launches use system fit by default.
    else:
        env["XE_METAL_UPSCALING"] = scaling
    log = work / "boot.log"
    with log.open("wb") as out, subprocess.Popen(
        [app / "Contents/MacOS/RinkSide"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=out, stderr=subprocess.STDOUT,
    ) as client:
        try:
            deadline = time.monotonic() + 90
            while time.monotonic() < deadline:
                if client.poll() is not None:
                    raise RuntimeError(f"Early exit, see {log}")
                report = log.read_text(errors="replace")
                if "IssueSwap #360 " in report:
                    break
                time.sleep(0.2)
            else:
                raise TimeoutError(f"Missing frame 360 in {log}")
            client.stdin.write(b"quit\n")
            client.stdin.flush()
            if client.wait(timeout=20):
                raise RuntimeError(f"Shutdown failed, see {log}")
        finally:
            if client.poll() is None:
                client.kill()
                client.wait()

    expected = f"display sync {'on' if sync else 'off'}, upscaling {scaling}"
    size = f"{1280 * scale}x{720 * scale}"
    for marker in (expected, f"Offline frame cap {fps} fps", f"guest output {size} painted", f"RT {size},"):
        if marker not in report:
            raise RuntimeError(f"Missing {marker} in {log}")
    if "Metal GPU FAULT" in report or (scaling != "metalfx" and "MetalFX spatial scaling" in report):
        raise RuntimeError(f"Unexpected Metal output, see {log}")
    if scaling == "system":
        fits = re.findall(r"system fit drawable (\d+)x(\d+) for (\d+)x(\d+)", report)
        if not fits:
            raise RuntimeError(f"Missing system fit dimensions in {log}")
        for fit in fits:
            w, h, screen_w, screen_h = map(int, fit)
            ratio = min(1, max(1280 * scale / screen_w, 720 * scale / screen_h))
            if abs(w - screen_w * ratio) > 0.51 or abs(h - screen_h * ratio) > 0.51:
                raise RuntimeError(f"Unexpected system fit {fit} in {log}")
        if screen_w >= 1280 * scale and screen_h >= 720 * scale:
            if f"guest output {size} painted with bilinear to {size}" not in report:
                raise RuntimeError(f"Expected a native-size pass in {log}")
    if scaling == "off":
        for w, h in re.findall(r"guest output " + size + r" painted .* to (\d+)x(\d+)", report):
            if int(w) > 1280 * scale or int(h) > 720 * scale:
                raise RuntimeError(f"Unexpected enlargement with upscaling off, see {log}")
    # Skip shader warmup. Slow Macs may fall below a cap, but must never exceed it.
    samples = {int(n): int(h) * 3600 + int(m) * 60 + float(s)
               for h, m, s, n in SWAP.findall(report)}
    elapsed = (samples[360] - samples[120]) % 86400
    measured = 240 / elapsed
    if measured > fps * 1.05:
        raise RuntimeError(f"{measured:.1f} exceeded {fps} fps, see {log}")
    print(f"{work.name} at {size} averaged {measured:.1f} submitted FPS with a {fps} cap, {expected}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, default=ROOT / "out/macos/RinkSide.app")
    parser.add_argument("--game", type=Path, default=ROOT / "out/game")
    args = parser.parse_args()
    root = ROOT / "out/evidence"
    root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="graphics-", dir=root))
    print("Disposable profiles and logs in", work, flush=True)
    for name, mode, fps, sync, scaling, scale in [
        ("windowed", 0, 90, False, None, 1),
        ("fullscreen-fit", 2, 90, True, "system", 1),
        ("bilinear", 0, 60, True, "bilinear", 1),
        ("borderless", 1, 60, True, "metalfx", 1),
        ("fullscreen", 2, 30, False, "off", 2),
    ]:
        run(args.app.resolve(), args.game.resolve(), work / name, mode, fps, sync, scaling, scale)
