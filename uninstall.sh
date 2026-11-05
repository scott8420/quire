#!/usr/bin/env bash
# Quire uninstall. Removes what ./install.sh put down.
#
#   ./uninstall.sh                   from ~/.local
#   ./uninstall.sh --system          from /usr/local (asks for sudo)
#   add --purge to also delete your presses, papers and recents
#   (~/.config/quire and ~/.local/share/quire). Asks first.
#
# Without --purge your calibration and stock libraries are kept, so a
# reinstall picks up where you left off.
set -euo pipefail

APP_ID="io.github.scott8420.Quire"
PREFIX="$HOME/.local"; SUDO=""; PURGE=0
for a in "$@"; do
    case "$a" in
        --system) PREFIX="/usr/local"; SUDO="sudo" ;;
        --purge)  PURGE=1 ;;
        *)        echo "usage: $0 [--system] [--purge]" >&2; exit 2 ;;
    esac
done

APPS="$PREFIX/share/applications"
ICONS="$PREFIX/share/icons/hicolor"
for f in "$PREFIX/bin/quire" "$APPS/$APP_ID.desktop" "$ICONS/scalable/apps/$APP_ID.svg"; do
    if [[ -e "$f" ]]; then $SUDO rm -f "$f"; echo "removed $f"; fi
done

command -v update-desktop-database >/dev/null && $SUDO update-desktop-database -q "$APPS" 2>/dev/null || true
command -v gtk4-update-icon-cache  >/dev/null && $SUDO gtk4-update-icon-cache -qtf "$ICONS" 2>/dev/null || true
command -v gtk-update-icon-cache   >/dev/null && $SUDO gtk-update-icon-cache  -qtf "$ICONS" 2>/dev/null || true

if (( PURGE )); then
    CFG="${XDG_CONFIG_HOME:-$HOME/.config}/quire"
    DAT="${XDG_DATA_HOME:-$HOME/.local/share}/quire"
    read -r -p "Delete $CFG and $DAT (presses, papers, recents)? [y/N] " ok
    if [[ "$ok" == [yY]* ]]; then rm -rf "$CFG" "$DAT"; echo "removed your Quire settings"; fi
fi
echo "Quire uninstalled from $PREFIX"
