#!/bin/sh
# Builds A1Edit.app with CMake and makes it self-contained: Qt and
# FFmpeg (its libraries and the ffmpeg and ffprobe programs) copied in by
# macdeployqt, ONNX Runtime for the AI tools, the icon (src/icon.icns), an
# ad-hoc signature, and a .dmg next to it.
#
#   bin/package-macos.sh [build-dir]
#
# Needs Qt 6 (qt-cmake and macdeployqt on PATH, or QT_ROOT set) and FFmpeg:
# bin/build-ffmpeg's (FFMPEG_ROOT set, as the CI does; built for macOS 12)
# or Homebrew's, with ffmpeg and ffprobe on PATH. The app targets macOS
# 13.3, what the bundled ONNX Runtime needs (A1EDIT_MACOS_MINIMUM).
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
VERSION="$(head -n1 "$ROOT/VERSION")"
BUILD="${1:-$ROOT/build-macos}"
mkdir -p "$BUILD"
BUILD="$(CDPATH= cd -- "$BUILD" && pwd)"
if [ -n "${QT_ROOT:-}" ]; then
    PATH="$QT_ROOT/bin:$PATH"
fi

# The icon first, so CMake puts it in the bundle and Info.plist names it.
# src/icon.icns is made from src/icon.svg by bin/make-icns.
cp "$ROOT/src/icon.icns" "$BUILD/a1edit.icns"

# With QT_ROOT, that Qt and no other: on a Mac with Homebrew's Qt too, a
# module could otherwise come from Homebrew (a 6.12 QtConcurrent beside a
# 6.9 QtCore stops the app at launch: "Symbol not found").
cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DA1EDIT_TESTS=OFF -DA1EDIT_UPDATES=ON \
      ${QT_ROOT:+-DCMAKE_PREFIX_PATH="$QT_ROOT"} ${QT_ROOT:+-DQt6_DIR="$QT_ROOT/lib/cmake/Qt6"} \
      ${FFMPEG_ROOT:+-DFFMPEG_ROOT="$FFMPEG_ROOT"} \
      -DCMAKE_OSX_DEPLOYMENT_TARGET="${A1EDIT_MACOS_MINIMUM:-13.3}"
cmake --build "$BUILD" --parallel

APP="$BUILD/A1Edit.app"
# macOS file names ignore case, so a1edit.app and A1Edit.app are usually
# the same folder: rename through a temporary name rather than copy.
rm -rf "$BUILD/A1Edit-package.app"
cp -R "$BUILD/a1edit.app" "$BUILD/A1Edit-package.app"
rm -rf "$APP"
mv "$BUILD/A1Edit-package.app" "$APP"
# CMake already copies the icon; this keeps a build made before the icon
# existed right too.
mkdir -p "$APP/Contents/Resources"
cp "$BUILD/a1edit.icns" "$APP/Contents/Resources/a1edit.icns"
/usr/libexec/PlistBuddy -c "Set :CFBundleIconFile a1edit.icns" "$APP/Contents/Info.plist" 2>/dev/null \
    || /usr/libexec/PlistBuddy -c "Add :CFBundleIconFile string a1edit.icns" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Add :NSMicrophoneUsageDescription string 'A1Edit records voice-over from the microphone.'" \
    "$APP/Contents/Info.plist" 2>/dev/null || true

# The ffmpeg and ffprobe programs go in beside a1edit (proxies, ingest,
# render previews, exports and media scans run them), so nobody has to
# install FFmpeg; the app puts its own folder first on PATH.
for tool in ffmpeg ffprobe; do
    src="$(command -v "$tool")" || { echo "$tool not found; run bin/build-ffmpeg or brew install ffmpeg" >&2; exit 1; }
    # Homebrew's are symlinks into the Cellar; copy the real file.
    cp -L "$src" "$APP/Contents/MacOS/$tool"
    chmod 755 "$APP/Contents/MacOS/$tool"
done

# Qt's frameworks, the QML it imports, and every non-system dylib the app
# and the ffmpeg and ffprobe programs link (FFmpeg's libraries).
macdeployqt "$APP" -qmldir="$ROOT/src/qml" -always-overwrite \
    -executable="$APP/Contents/MacOS/ffmpeg" -executable="$APP/Contents/MacOS/ffprobe"

# Every bundled Qt framework must be the same Qt as QtCore.
core="$(/usr/libexec/PlistBuddy -c "Print :CFBundleVersion" "$APP/Contents/Frameworks/QtCore.framework/Resources/Info.plist")"
mixed=0
for fw in "$APP"/Contents/Frameworks/Qt*.framework; do
    v="$(/usr/libexec/PlistBuddy -c "Print :CFBundleVersion" "$fw/Resources/Info.plist" 2>/dev/null || echo "?")"
    if [ "$v" != "$core" ]; then
        echo "$(basename "$fw") is Qt $v, QtCore is Qt $core" >&2
        mixed=1
    fi
done
[ "$mixed" -eq 0 ] || { echo "Mixed Qt versions in the bundle; set QT_ROOT to one Qt and rebuild from a clean build folder" >&2; exit 1; }

# ONNX Runtime, which runs the AI tools' models (the models themselves are
# downloaded when first used). The app looks in Contents/Frameworks. The
# official build is universal; keep only this Mac's half.
ORT="$("$ROOT/bin/fetch-onnxruntime" "$BUILD/onnxruntime")"
mkdir -p "$APP/Contents/Frameworks" "$APP/Contents/Resources/onnxruntime"
lipo "$ORT"/lib/libonnxruntime.1.*.dylib -thin "$(uname -m)" \
    -output "$APP/Contents/Frameworks/libonnxruntime.dylib"
install_name_tool -id @rpath/libonnxruntime.dylib "$APP/Contents/Frameworks/libonnxruntime.dylib"
cp "$ORT/LICENSE" "$ORT/ThirdPartyNotices.txt" "$APP/Contents/Resources/onnxruntime/"

# Sparkle 2, which checks for updates and installs them (src/updater.h):
# the framework in Contents/Frameworks, loaded at run time, and the key
# releases are signed with in Info.plist (bin/make-appcast signs them).
# Updates are found by themselves but always installed by a click
# (SUAllowsAutomaticUpdates false): an editor mustn't restart mid-edit.
SPARKLE_VERSION=2.10.1
SPARKLE_SHA256=1a856d2a9edb8e628de88121d7be04cf0e2167f8641650b78fca00b14244cf27
SPARKLE_DIR="$BUILD/sparkle-$SPARKLE_VERSION"
if [ ! -d "$SPARKLE_DIR/Sparkle.framework" ]; then
    mkdir -p "$SPARKLE_DIR"
    curl -fsSL -o "$SPARKLE_DIR.tar.xz" \
        "https://github.com/sparkle-project/Sparkle/releases/download/$SPARKLE_VERSION/Sparkle-$SPARKLE_VERSION.tar.xz"
    echo "$SPARKLE_SHA256  $SPARKLE_DIR.tar.xz" | shasum -a 256 -c - >/dev/null \
        || { echo "Sparkle-$SPARKLE_VERSION.tar.xz: checksum mismatch" >&2; exit 1; }
    tar -xJf "$SPARKLE_DIR.tar.xz" -C "$SPARKLE_DIR" ./Sparkle.framework ./LICENSE
fi
rm -rf "$APP/Contents/Frameworks/Sparkle.framework"
mkdir -p "$APP/Contents/Resources/sparkle"
cp "$SPARKLE_DIR/LICENSE" "$APP/Contents/Resources/sparkle/LICENSE"
ditto "$SPARKLE_DIR/Sparkle.framework" "$APP/Contents/Frameworks/Sparkle.framework"
plist="$APP/Contents/Info.plist"
for entry in "SUPublicEDKey string $(cat "$ROOT/assets/sparkle-public-key.txt")" \
             "SUEnableAutomaticChecks bool true" \
             "SUAllowsAutomaticUpdates bool false" \
             "SUFeedURL string https://github.com/panelab/a1edit/releases/latest/download/appcast-macos-$(uname -m).xml"; do
    set -- $entry
    /usr/libexec/PlistBuddy -c "Delete :$1" "$plist" 2>/dev/null || true
    /usr/libexec/PlistBuddy -c "Add :$1 $2 $3" "$plist"
done

# A1Edit's own licence and the notices for what it bundles, as the Linux
# and Windows packages ship them. Before signing: a file added after
# codesign breaks the seal.
cp -R "$ROOT/licenses" "$APP/Contents/Resources/"
cp "$ROOT/LICENSE" "$ROOT/THIRD-PARTY-NOTICES.md" "$APP/Contents/Resources/"

codesign --force --deep --sign - "$APP"

DMG="$BUILD/A1Edit-$VERSION-$(uname -m).dmg"
rm -f "$DMG"
# hdiutil fails now and then with "Resource busy" on GitHub's Macs (a disk
# image service still holding the last one): try a few times.
for try in 1 2 3 4 5; do
    hdiutil create -volname A1Edit -srcfolder "$APP" -ov -format UDZO "$DMG" >/dev/null && break
    [ "$try" -lt 5 ] || exit 1
    echo "hdiutil failed; trying again in $((try * 5)) s" >&2
    sleep $((try * 5))
done
echo "Packaged $APP and $DMG"
