#!/bin/zsh
set -euo pipefail
cd "$(dirname "$0")"

APP=build/CRT.app
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
cp Info.plist "$APP/Contents/Info.plist"

swiftc -O -swift-version 5 -target arm64-apple-macos14.0 \
  Sources/*.swift \
  -framework AppKit -framework SwiftUI -framework Metal -framework MetalKit \
  -framework ScreenCaptureKit -framework CoreVideo -framework CoreMedia -framework Carbon \
  -o "$APP/Contents/MacOS/CRT"

# Sabit kimlikle imzala ki macOS Ekran Kaydı iznini her derlemede sıfırlamasın
ID=$(security find-identity -p codesigning | awk '/"CRT Local Signing"/ {print $2; exit}')
if [[ -n "$ID" ]]; then
  codesign --force --sign "$ID" --identifier local.crtfilter.app "$APP"
else
  echo "Uyarı: 'CRT Local Signing' bulunamadı, ad-hoc imzalanıyor (izin her derlemede sıfırlanır)"
  codesign --force --sign - "$APP"
fi
echo "Hazır: $APP"
