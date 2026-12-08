#!/bin/bash
# CRT filtresini kaldır
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
pkill -x crt 2>/dev/null || true
command -v gnome-extensions >/dev/null && gnome-extensions disable crt@local.crtfilter 2>/dev/null || true
rm -rf "$DATA/gnome-shell/extensions/crt@local.crtfilter"
rm -f "$HOME/.local/bin/crt" "$DATA/applications/crt.desktop" "$DATA/icons/hicolor/scalable/apps/crt-filter.svg"
# Hyprland'de kalmış olabilecek ayarları sıfırla
command -v hyprctl >/dev/null && [ -n "$HYPRLAND_INSTANCE_SIGNATURE" ] && hyprctl reload >/dev/null || true
echo "Kaldırıldı. Ayarlar ~/.config/crt içinde duruyor (istersen silebilirsin)."
