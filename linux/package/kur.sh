#!/bin/bash
# CRT Filtresi - hazır derlenmiş paketi kur (sudo gerekmez)
set -e
cd "$(dirname "$0")"
BIN="$HOME/.local/bin"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"

# Çalışma için gereken sistem kütüphaneleri (masaüstü sistemlerde hemen hep kurulu)
MISSING=$(ldd ./crt 2>/dev/null | grep "not found" | awk '{print $1}' || true)
if [ -n "$MISSING" ]; then
  echo "Eksik sistem kütüphaneleri: $MISSING"
  if command -v apt-get >/dev/null; then echo "Kurmak için: sudo apt install libgtk-3-0 libgl1 libxcomposite1 libxdamage1 libxrandr2"
  elif command -v dnf >/dev/null; then echo "Kurmak için: sudo dnf install gtk3 mesa-libGL libXcomposite libXdamage libXrandr"
  elif command -v pacman >/dev/null; then echo "Kurmak için: sudo pacman -S gtk3 mesa libxcomposite libxdamage libxrandr"
  fi
  exit 1
fi

pkill -x crt 2>/dev/null || true
mkdir -p "$BIN" "$DATA/applications" "$DATA/icons/hicolor/scalable/apps"
install -m 755 crt "$BIN/crt"
install -m 644 crt-filter.svg "$DATA/icons/hicolor/scalable/apps/crt-filter.svg"
sed "s|^Exec=crt|Exec=$BIN/crt|" crt.desktop > "$DATA/applications/crt.desktop"
chmod +x "$DATA/applications/crt.desktop"
command -v update-desktop-database >/dev/null && update-desktop-database -q "$DATA/applications" 2>/dev/null || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t "$DATA/icons/hicolor" 2>/dev/null || true
# Masaüstüne kısayol (masaüstü klasörü varsa)
DESK=$(command -v xdg-user-dir >/dev/null && xdg-user-dir DESKTOP || echo "$HOME/Desktop")
if [ -d "$DESK" ]; then
  cp "$DATA/applications/crt.desktop" "$DESK/crt.desktop"
  chmod +x "$DESK/crt.desktop"
  command -v gio >/dev/null && gio set "$DESK/crt.desktop" metadata::trusted true 2>/dev/null || true
fi
echo "Kuruldu. Uygulama menüsünde ve masaüstünde 'CRT Filtresi' olarak görünüyor."

# GNOME: Wayland'de filtreyi GNOME Shell eklentisi uygular
if command -v gnome-shell >/dev/null; then
  UUID=crt@local.crtfilter
  EXT="$DATA/gnome-shell/extensions/$UUID"
  rm -rf "$EXT"; mkdir -p "$EXT"
  cp -r gnome-extension/$UUID/* "$EXT/"
  command -v glib-compile-schemas >/dev/null && glib-compile-schemas "$EXT/schemas" || true
  gnome-extensions enable $UUID 2>/dev/null || true
  if [ "$XDG_SESSION_TYPE" = "wayland" ]; then
    echo ""
    echo ">> GNOME (Wayland): eklentinin yüklenmesi için oturumu BİR KEZ kapatıp tekrar aç."
    echo "   Sonra 'CRT Filtresi'ni menüden aç; aç/kapat üst paneldeki ekran simgesinden."
    exit 0
  fi
fi

nohup "$BIN/crt" >/dev/null 2>&1 &
echo "CRT başlatıldı (aç/kapat: Ctrl+Alt+Shift+C)."
