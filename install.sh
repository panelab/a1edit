#!/bin/sh
# Installs A1Edit on macOS or Linux from the latest GitHub release.
#
#   curl -fsSL https://raw.githubusercontent.com/panelab/a1edit/master/install.sh | sh
#
# macOS   the .dmg's A1Edit.app into /Applications (or ~/Applications when
#         /Applications isn't writable); Sparkle keeps it up to date.
# Linux   the AppImage into ~/.local/share/a1edit, a1edit on PATH in
#         ~/.local/bin, and a menu entry; it updates itself. With
#         A1EDIT_FORMAT=deb on Debian or Ubuntu, the .deb through apt.
#
# Every download is checked against the release's SHA256SUMS.txt.
#
#   A1EDIT_VERSION=0.0.1-beta   a given version instead of the latest
#   A1EDIT_FORMAT=deb           Linux: the .deb (sudo apt) rather than the AppImage
#   sh install.sh --uninstall   remove what this script installed
set -eu

REPO="panelab/a1edit"
FORMAT="${A1EDIT_FORMAT:-appimage}"

say() { printf '%s\n' "$*"; }
die() { printf 'A1Edit install: %s\n' "$*" >&2; exit 1; }
need() { command -v "$1" >/dev/null 2>&1 || die "needs $1"; }

need curl
need uname

OS="$(uname -s)"
ARCH="$(uname -m)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
BIN="$HOME/.local/bin"

uninstall() {
    case "$OS" in
        Darwin)
            for app in /Applications/A1Edit.app "$HOME/Applications/A1Edit.app"; do
                [ -d "$app" ] && rm -rf "$app" && say "Removed $app"
            done ;;
        Linux)
            rm -rf "$DATA/a1edit/A1Edit.AppImage" "$DATA/a1edit/icon.svg"
            rmdir "$DATA/a1edit" 2>/dev/null || true
            rm -f "$BIN/a1edit" "$DATA/applications/a1edit.desktop"
            command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$DATA/applications" || true
            say "Removed the AppImage, ~/.local/bin/a1edit and the menu entry"
            if command -v dpkg >/dev/null 2>&1 && dpkg -s a1edit >/dev/null 2>&1; then
                say "The a1edit .deb is installed too: sudo apt remove a1edit"
            fi ;;
    esac
    say "Your projects, settings and caches were left in place."
    exit 0
}
[ "${1:-}" = "--uninstall" ] && uninstall

# The version: given, or the tag the latest release redirects to.
VERSION="${A1EDIT_VERSION:-}"
if [ -z "$VERSION" ]; then
    url="$(curl -fsSLI -o /dev/null -w '%{url_effective}' "https://github.com/$REPO/releases/latest")" \
        || die "couldn't reach GitHub"
    VERSION="${url##*/tag/v}"
    [ -n "$VERSION" ] && [ "$VERSION" != "$url" ] || die "couldn't find the latest release"
fi
BASE="https://github.com/$REPO/releases/download/v$VERSION"

TMP="$(mktemp -d)"
cleanup() {
    [ -n "${MOUNT:-}" ] && hdiutil detach -quiet "$MOUNT" 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT INT TERM

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
    else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

# Downloads release file $1 into $TMP and checks it against SHA256SUMS.txt.
fetch() {
    say "Downloading $1"
    curl -fL --progress-bar -o "$TMP/$1" "$BASE/$1" || die "couldn't download $BASE/$1"
    [ -f "$TMP/SHA256SUMS.txt" ] || curl -fsSL -o "$TMP/SHA256SUMS.txt" "$BASE/SHA256SUMS.txt" \
        || die "couldn't download SHA256SUMS.txt"
    want="$(grep " $1\$" "$TMP/SHA256SUMS.txt" | cut -d' ' -f1)"
    [ -n "$want" ] || die "$1 isn't listed in SHA256SUMS.txt"
    [ "$(sha256 "$TMP/$1")" = "$want" ] || die "$1 doesn't match its SHA-256; nothing was installed"
}

case "$OS" in
Darwin)
    need hdiutil
    case "$ARCH" in arm64) ;; x86_64) ;; *) die "no build for $ARCH Macs" ;; esac
    major="$(sw_vers -productVersion | cut -d. -f1)"
    minor="$(sw_vers -productVersion | cut -d. -f2)"
    if [ "$major" -lt 13 ] || { [ "$major" -eq 13 ] && [ "${minor:-0}" -lt 3 ]; }; then
        die "needs macOS 13.3 or later (this Mac has $(sw_vers -productVersion))"
    fi
    dmg="A1Edit-$VERSION-$ARCH.dmg"
    fetch "$dmg"
    MOUNT="$TMP/mount"
    mkdir -p "$MOUNT"
    hdiutil attach -nobrowse -readonly -quiet -mountpoint "$MOUNT" "$TMP/$dmg" || die "couldn't open $dmg"
    DEST=/Applications
    [ -w "$DEST" ] || { DEST="$HOME/Applications"; mkdir -p "$DEST"; }
    if pgrep -x a1edit >/dev/null 2>&1; then
        say "A1Edit is running: quit it first, then run this again."
        exit 1
    fi
    rm -rf "$DEST/A1Edit.app"
    ditto "$MOUNT/A1Edit.app" "$DEST/A1Edit.app"
    # Not notarized yet: without this, the first open needs right-click > Open.
    xattr -dr com.apple.quarantine "$DEST/A1Edit.app" 2>/dev/null || true
    say "Installed A1Edit $VERSION in $DEST. Open it from Launchpad or: open -a A1Edit"
    ;;
Linux)
    case "$ARCH" in x86_64) DEBARCH=amd64 ;; aarch64|arm64) ARCH=aarch64; DEBARCH=arm64 ;;
        *) die "no build for $ARCH" ;; esac
    if [ "$FORMAT" = deb ]; then
        command -v apt-get >/dev/null 2>&1 || die "A1EDIT_FORMAT=deb needs apt (Debian, Ubuntu)"
        deb="a1edit_${VERSION}_$DEBARCH.deb"
        fetch "$deb"
        SUDO=""; [ "$(id -u)" -eq 0 ] || SUDO=sudo
        chmod 644 "$TMP/$deb"
        $SUDO apt-get install -y "$TMP/$deb"
        say "Installed A1Edit $VERSION. Start it from the menu or with: a1edit"
        exit 0
    fi
    image="A1Edit-$VERSION-$ARCH.AppImage"
    fetch "$image"
    mkdir -p "$DATA/a1edit" "$BIN" "$DATA/applications"
    # Kept where the app can replace it when it updates itself.
    install -m 755 "$TMP/$image" "$DATA/a1edit/A1Edit.AppImage"
    curl -fsSL -o "$DATA/a1edit/icon.svg" "https://raw.githubusercontent.com/$REPO/v$VERSION/src/icon.svg" || true
    ln -sf "$DATA/a1edit/A1Edit.AppImage" "$BIN/a1edit"
    # The AppImage mounts itself with FUSE (its runtime carries the library
    # and needs only fusermount); without that it unpacks at each start.
    run="$DATA/a1edit/A1Edit.AppImage"
    if ! command -v fusermount3 >/dev/null 2>&1 && ! command -v fusermount >/dev/null 2>&1; then
        run="env APPIMAGE_EXTRACT_AND_RUN=1 $run"
        say "Note: FUSE isn't installed, so A1Edit unpacks itself at each start."
        say "      Installing it makes starts faster (Debian, Ubuntu: sudo apt install fuse3)."
    fi
    cat > "$DATA/applications/a1edit.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=A1Edit
Comment=Edit video on a multitrack timeline
Exec=$run %F
Icon=$DATA/a1edit/icon.svg
Terminal=false
Categories=AudioVideo;Video;AudioVideoEditing;
MimeType=application/x-a1edit-project;video/mp4;video/quicktime;video/x-matroska;video/webm;
StartupWMClass=a1edit
DESKTOP
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$DATA/applications" || true
    say "Installed A1Edit $VERSION. Start it from the menu or with: a1edit"
    case ":$PATH:" in *":$BIN:"*) ;; *) say "Add ~/.local/bin to PATH to run a1edit from a terminal." ;; esac
    ;;
*)
    die "this script is for macOS and Linux; on Windows run in PowerShell:
  irm https://raw.githubusercontent.com/$REPO/master/install.ps1 | iex"
    ;;
esac
