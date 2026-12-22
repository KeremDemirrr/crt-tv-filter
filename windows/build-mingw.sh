#!/bin/bash
# macOS/Linux üzerinden Windows'a çapraz derleme (brew install mingw-w64)
set -e
cd "$(dirname "$0")"
CXX=x86_64-w64-mingw32-g++
WR=x86_64-w64-mingw32-windres
mkdir -p build
$WR crt.rc -O coff -o build/crt.res.o
$CXX -std=c++17 -O2 -municode -mwindows -static \
  -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
  src/main.cpp src/overlay.cpp src/cursor.cpp src/magcapture.cpp src/settings_ui.cpp build/crt.res.o \
  -o build/CRT.exe \
  -ld3d11 -ldxgi -ldcomp -ld3dcompiler -lcomctl32 -lshell32 -lwtsapi32 -luser32 -lgdi32 -lole32 -lwinmm
$WR crt-uiaccess.rc -O coff -o build/crt-uiaccess.res.o
$CXX -std=c++17 -O2 -municode -mwindows -static \
  -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
  src/main.cpp src/overlay.cpp src/cursor.cpp src/magcapture.cpp src/settings_ui.cpp build/crt-uiaccess.res.o \
  -o build/CRT-uiaccess.exe \
  -ld3d11 -ldxgi -ldcomp -ld3dcompiler -lcomctl32 -lshell32 -lwtsapi32 -luser32 -lgdi32 -lole32 -lwinmm
echo "Hazır: $(pwd)/build/CRT.exe ve CRT-uiaccess.exe"
