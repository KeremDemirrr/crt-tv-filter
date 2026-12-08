#!/bin/bash
# CRT Filtresi - kaldır
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
"$HOME/.local/bin/crt" --off 2>/dev/null || true
pkill -x crt 2>/dev/null || true
command -v gnome-extensions >/dev/null && gnome-extensions disable crt@local.crtfilter 2>/dev/null || true
DESK=$(command -v xdg-user-dir >/dev/null && xdg-user-dir DESKTOP || echo "$HOME/Desktop")
rm -rf "$DATA/gnome-shell/extensions/crt@local.crtfilter"
rm -f "$HOME/.local/bin/crt" "$DATA/applications/crt.desktop" "$DATA/icons/hicolor/scalable/apps/crt-filter.svg" "$DESK/crt.desktop"
echo "Kaldırıldı. Ayarlar ~/.config/crt içinde duruyor (istersen silebilirsin)."
