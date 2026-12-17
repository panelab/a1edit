"""Run isolated A1Edit benchmarks on Linux, macOS or Windows.

python tests/perf/editor.py build-cmake/a1edit_tests --runs 5
Use a release build, ffmpeg on PATH and a graphical session for the GPU test.
Each test runs separately so starting decoders or compiling shaders in one
workload cannot shift the timing of the next. Qt reports unavailable devices.
"""
import argparse
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile


def measure(binary, runs, clips, folder):
    env = dict(os.environ, A1EDIT_HOME=str(folder), A1EDIT_GPU_BENCH="1",
               A1EDIT_TOOLS_BENCH="1", A1EDIT_NAV_BENCH=str(clips))
    log = folder / "results.txt"
    for case, patterns in [
        ("benchTimelineNavigation", {
            label + " (ns)": r"(?<!repeat )" + re.escape(label) + r" \d+ clips, ([\d.e+]+) ns/call"
            for label in ("targeted edit", "viewport", "linked selection", "scrub", "repeat scrub")
        }),
        ("benchEditingTools", {
            label + " (us)": re.escape(label) + r" ([\d.e+]+) us/call"
            for label in ("record 4096 keys", "razor selection", "empty cut", "audio gain", "static properties",
                          "static effects", "mask feather")
        }),
        ("gpuUploadsKeptAcrossRedraws", {
            "paused redraw (ms)": r"GPU redraw: paused ([\d.]+) ms",
            "new picture (ms)": r"playing ([\d.]+) ms,",
        }),
        ("exportRepeatedSequenceFrames", {
            "double-rate export (ms)": r'double rate export "([^"]+)" (\d+) ms',
        }),
    ]:
        samples = {}
        for _ in range(runs):
            proc = subprocess.run([str(binary), case, "-o", f"{log},txt"],
                                  env=env, timeout=180)
            report = log.read_text(encoding="utf-8", errors="replace")
            if proc.returncode or "FAIL!" in report:
                raise SystemExit(report)
            if "SKIP " in report:
                print(next(line for line in report.splitlines() if "SKIP " in line))
                break
            for label, pattern in patterns.items():
                matches = list(re.finditer(pattern, report))
                if not matches:
                    raise SystemExit(f"Missing {label} in {report}")
                for match in matches:
                    *backend, value = match.groups()
                    key = " ".join([*backend, label])
                    samples.setdefault(key, []).append(float(value))
        for key, values in samples.items():
            print(f"{key}    median {median(values):.3f}    "
                  f"range {min(values):.3f}–{max(values):.3f}    n={len(values)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--clips", type=int, default=10000)
    args = parser.parse_args()
    if args.runs < 1 or args.clips < 32:
        parser.error("Use at least one run and 32 clips")
    with tempfile.TemporaryDirectory() as tmp:
        measure(args.binary.resolve(), args.runs, args.clips, Path(tmp))
