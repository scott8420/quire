#!/usr/bin/env bash
# Quire install. Puts the app where GNOME finds it: the binary, a launcher
# entry ("Open With" for PDFs too) and the icon.
#
#   ./install.sh            for you only, under ~/.local    (no sudo)
#   ./install.sh --system   for every user, under /usr/local (asks for sudo)
#
# Builds first if ./build/quire is missing. Undo with ./uninstall.sh (same flag).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

APP_ID="io.github.scott8420.Quire"
PREFIX="$HOME/.local"; SUDO=""
case "${1:-}" in
    "")        ;;
    --system)  PREFIX="/usr/local"; SUDO="sudo" ;;
    *)         echo "usage: $0 [--system]" >&2; exit 2 ;;
esac

[[ -x build/quire ]] || ./build.sh

BIN="$PREFIX/bin"
APPS="$PREFIX/share/applications"
ICONS="$PREFIX/share/icons/hicolor"

$SUDO install -Dm755 build/quire "$BIN/quire"

# The launcher icon: its own full-colour file, so it reads on a light or a
# dark launcher (the in-app logo is symbolic and would draw as a black mark).
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
$SUDO install -Dm644 "resources/icons/$APP_ID.svg" "$ICONS/scalable/apps/$APP_ID.svg"

cat > "$tmp/$APP_ID.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Quire
Comment=Impose a PDF manuscript into signatures for hand bookbinding
Exec=$BIN/quire %f
Icon=$APP_ID
Terminal=false
Categories=Graphics;Publishing;
MimeType=application/pdf;
StartupWMClass=$APP_ID
StartupNotify=true
EOF
$SUDO install -Dm644 "$tmp/$APP_ID.desktop" "$APPS/$APP_ID.desktop"

# Refresh the caches when the tools are there; harmless when they are not.
command -v update-desktop-database >/dev/null && $SUDO update-desktop-database -q "$APPS" || true
command -v gtk4-update-icon-cache  >/dev/null && $SUDO gtk4-update-icon-cache -qtf "$ICONS" || true
command -v gtk-update-icon-cache   >/dev/null && $SUDO gtk-update-icon-cache  -qtf "$ICONS" || true

echo "Installed Quire under $PREFIX"
echo "  $BIN/quire"
echo "  $APPS/$APP_ID.desktop"
echo "  $ICONS/scalable/apps/$APP_ID.svg"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "Note: $BIN is not on your PATH (the launcher works regardless)." ;; esac
