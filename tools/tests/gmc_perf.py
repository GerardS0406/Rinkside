"""Replay original and patched GMC guest functions with the same inputs (Windows, VS shell with clang++).
Run after game codegen: python tools/tests/gmc_perf.py --sdk <ReXGlue install> [--template <json[.gz]>]

Failures to catch before changing the client:
* polling: idle spinning, excessive slow-request pump calls, stale backoff across requests,
  early exit on pending status, lost error/body length, changing the order of the two pump calls,
  slow polling while a reply flows, failing to back off again when the transfer stalls
* writer: stale append offsets, changes to bounded copies, truncation or return lengths
* reader: incorrect parent, prefix or hash collision, later duplicate winning, stale indices across
  replies, unknown keys treated as valid, missing or reordered writes
* player weights: disabled adjustment, strict first boundary, exact multiples, remainder, sign,
  wrap, minimum clamp and unexpected changes in guest registers.
"""
import argparse
import gzip
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "out/gmc-perf"
CLIENT = ROOT / "online/client/gm-connected"


def functions():
    # Keep the game code outside the test sources. Link the original and replacement side by side.
    pending = {"83193BA0", "8312D960", "82A5CBB0", "8265DB48", "8265D440", "8265D4C0"}
    for path in (ROOT / "generated/default").glob("nhllegacy_recomp.*.cpp"):
        data = path.read_bytes()
        for addr in sorted(pending):
            marker = f"DEFINE_REX_FUNC(sub_{addr})".encode()
            if marker in data:
                name = "sub_" if addr in ("8265DB48", "8265D4C0") else "original_"
                start = data.index(marker) + len(marker)
                yield f"REX_EXTERN({name}{addr})" + data[start:data.index(b"\n}", start)+2].decode()
                pending.remove(addr)
        if not pending:
            break
    if pending:
        raise SystemExit(f"Missing recompiled functions {pending}")
    patched = (CLIENT / "gmc32_patched.gen.cpp").read_text(encoding="utf-8")
    for addr in ("83193BA0", "8312D960", "82A5CBB0", "8265D440"):
        marker = f'extern "C" REX_FUNC({"gmc32_" if addr in ("83193BA0", "8312D960") else ""}sub_{addr})'
        start = patched.index(marker) + len(marker)
        yield f"REX_EXTERN(patched_{addr})" + patched[start:patched.index("\n}", start)+2]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--sdk", type=Path, required=True)
    ap.add_argument("--template", type=Path)
    args = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "guest.inc").write_text("\n".join(functions()), encoding="utf-8")
    # Optional real field names and order. No player values go into the artifact.
    names = [f"{section} {key}" for section in range(3) for key in ["id", "idExtra", *[f"stat{i}" for i in range(70)]]]
    if args.template:
        with (gzip.open if args.template.suffix == ".gz" else open)(args.template, "rt", encoding="utf-8") as f:
            players = json.load(f)["players"]
        sections = {}
        for player in players:
            for section, fields in player.items():
                if isinstance(fields, dict):
                    sections.setdefault(section, {}).update(fields)
        names = [f"{i} {key}" for i, fields in enumerate(sections.values()) for key in fields]
    (OUT / "fields.txt").write_text("\n".join(names), encoding="utf-8")
    exe = OUT / "replay.exe"
    subprocess.run(["clang++", "-std=c++23", "-O2", "-march=x86-64-v3", "-DNOMINMAX",
                    "-DSPDLOG_COMPILED_LIB", "-DSPDLOG_FMT_EXTERNAL", "-I", ROOT,
                    "-isystem", args.sdk.resolve() / "include", "-I", OUT, ROOT / "tools/tests/gmc_perf.cpp",
                    "-o", exe], cwd=OUT, check=True)
    result = subprocess.run([exe], cwd=OUT, capture_output=True, text=True, timeout=60,
                            env=dict(os.environ, NHL_GMC_FAST="1"))
    (OUT / "results.log").write_text(result.stdout + result.stderr, encoding="utf-8")
    print(result.stdout, result.stderr, file=sys.stderr if result.returncode else sys.stdout)
    result.check_returncode()


if __name__ == "__main__":
    main()
