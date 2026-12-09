#!/bin/bash
# Edit-core benchmark on macOS or Linux: 600 clips on three video and three
# audio tracks, a blur on every video clip (keyframed on a third), 1,000
# extra items in the Project panel. Runs tests/perf/edit-core.json offscreen
# with A1EDIT_PERF=1 and prints its SETUP, BENCH, IDLE and SAVE lines.
#   tests/perf/edit-core.sh [app binary]    (default build-cmake's)
# BIG=100 BIN=1000 set the size; W the scratch folder.
set -u
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
APP="${1:-}"
if [ -z "$APP" ]; then
    APP="$ROOT/build-cmake/a1edit"
    [ -x "$ROOT/build-cmake/a1edit.app/Contents/MacOS/a1edit" ] && APP="$ROOT/build-cmake/a1edit.app/Contents/MacOS/a1edit"
fi
W="${W:-${TMPDIR:-/tmp}/a1edit-editcore-$USER}"
mkdir -p "$W/media"
if [ ! -f "$W/media/a.mp4" ]; then
    ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=s=1920x1080:r=30:d=6" -f lavfi -i "sine=f=330:d=6" \
        -c:v libx264 -pix_fmt yuv420p -c:a aac -shortest "$W/media/a.mp4"
    ffmpeg -hide_banner -loglevel error -y -f lavfi -i "mandelbrot=s=1920x1080:r=30" -f lavfi -i "anoisesrc=d=4:a=0.3" \
        -t 4 -c:v libx264 -pix_fmt yuv420p -c:a aac "$W/media/b.mp4"
fi
rm -rf "$W/home"; mkdir -p "$W/home"
rm -f "$W/big.a1edit"
A1EDIT_HOME="$W/home" HOME="$W/home" "$APP" new "$W/big.a1edit" "$W/media/a.mp4" "$W/media/b.mp4" "$W/media/a.mp4" >/dev/null
python3 "$ROOT/tests/perf/make-big.py" "$W/big.a1edit" "${BIG:-100}" "${BIN:-1000}" "$W/media"
start=$(python3 -c 'import time; print(time.time())')
A1EDIT_HOME="$W/home" HOME="$W/home" XDG_STATE_HOME="$W/home/state" XDG_CONFIG_HOME="$W/home/config" XDG_CACHE_HOME="$W/home/cache" \
    QT_QPA_PLATFORM="${PLATFORM:-offscreen}" QT_FORCE_STDERR_LOGGING=1 A1EDIT_PERF=1 \
    A1EDIT_SCRIPT="$ROOT/tests/perf/edit-core.json" "$APP" "$W/big.a1edit" >"$W/out.txt" 2>"$W/err.txt"
rc=$?
grep -oE "(^|= )(SETUP|KEYS|BENCH|IDLE5s|SAVEBG|SAVESYNC) .*" "$W/out.txt" | sed "s/^= //"
grep -E "script: (error|FAILED)" "$W/out.txt"
echo "rc=$rc (full output in $W/out.txt, $W/err.txt)"
