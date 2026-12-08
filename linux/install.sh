#!/bin/bash
# CRT filtresi - derle ve kullanıcı klasörüne kur (sudo gerekmez; sadece eksik paket varsa paket yöneticisi ister)
set -e
cd "$(dirname "$0")"

need_pkgs() {
  if command -v apt-get >/dev/null; then
    echo "sudo apt install build-essential cmake pkg-config libgtk-3-dev libx11-dev libxcomposite-dev libxdamage-dev libxfixes-dev libxext-dev libxrandr-dev libgl-dev libayatana-appindicator3-dev"
  elif command -v dnf >/dev/null; then
    echo "sudo dnf install gcc-c++ cmake pkgconf gtk3-devel libX11-devel libXcomposite-devel libXdamage-devel libXfixes-devel libXext-devel libXrandr-devel mesa-libGL-devel libayatana-appindicator-gtk3-devel"
  elif command -v pacman >/dev/null; then
    echo "sudo pacman -S --needed base-devel cmake pkgconf gtk3 libx11 libxcomposite libxdamage libxfixes libxext libxrandr mesa libayatana-appindicator"
  elif command -v zypper >/dev/null; then
    echo "sudo zypper install gcc-c++ cmake pkg-config gtk3-devel libX11-devel libXcomposite-devel libXdamage-devel libXfixes-devel libXext-devel libXrandr-devel Mesa-libGL-devel libayatana-appindicator3-devel"
  else
    echo "(paket yöneticisi tanınmadı) GTK3, X11 (Xcomposite, Xdamage, Xfixes, Xext, Xrandr), OpenGL geliştirme paketleri, cmake, g++"
  fi
}

for tool in cmake pkg-config g++; do
  if ! command -v $tool >/dev/null; then
    echo "Eksik araç: $tool. Gerekli paketleri kurmak için:"; need_pkgs; exit 1
  fi
done
if ! pkg-config --exists gtk+-3.0 x11 xcomposite xdamage xfixes xext xrandr gl; then
  echo "Eksik geliştirme paketleri var. Kurmak için:"; need_pkgs; exit 1
fi

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc 2>/dev/null || echo 2)"

BIN="$HOME/.local/bin"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
mkdir -p "$BIN" "$DATA/applications" "$DATA/icons/hicolor/scalable/apps"
install -m 755 build/crt "$BIN/crt"
install -m 644 data/crt-filter.svg "$DATA/icons/hicolor/scalable/apps/crt-filter.svg"
sed "s|^Exec=crt|Exec=$BIN/crt|" data/crt.desktop > "$DATA/applications/crt.desktop"
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q "$DATA/icons/hicolor" 2>/dev/null || true
echo "Kuruldu: $BIN/crt"

# GNOME: Wayland'de filtreyi GNOME Shell eklentisi uygular
if command -v gnome-shell >/dev/null; then
  UUID=crt@local.crtfilter
  EXT="$DATA/gnome-shell/extensions/$UUID"
  rm -rf "$EXT"
  mkdir -p "$EXT"
  cp -r gnome-extension/$UUID/* "$EXT/"
  cp shared/crt_core.glsl "$EXT/"
  glib-compile-schemas "$EXT/schemas"
  gnome-extensions enable $UUID 2>/dev/null || true
  echo "GNOME eklentisi kuruldu: $EXT"
  if [ "$XDG_SESSION_TYPE" = "wayland" ]; then
    echo ">> Wayland'de yeni eklenti ancak oturum yeniden açılınca yüklenir: oturumu kapatıp tekrar aç."
  fi
fi

case ":$PATH:" in
  *":$BIN:"*) ;;
  *) echo "Not: $BIN PATH'te değil. Uygulamayı menüden 'CRT Filtresi' ile ya da $BIN/crt ile açabilirsin." ;;
esac
echo "Başlatmak için: crt   (aç/kapat: Ctrl+Alt+Shift+C)"
