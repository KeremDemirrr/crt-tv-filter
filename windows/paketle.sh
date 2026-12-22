#!/bin/bash
# Derle ve dağıtım zip'ini oluştur: ../dist/release/CRT-TV-Filter-Windows.zip
set -e
cd "$(dirname "$0")"
./build-mingw.sh >/dev/null
P=../dist/Windows
rm -rf $P && mkdir -p $P/dosyalar ../dist/release
cp build/CRT.exe $P/CRT-TV-Filter.exe
cp BENIOKU.txt $P/
cp tam-kapsama/kur.cmd $P/KUR.cmd
cp tam-kapsama/kaldir.cmd $P/KALDIR.cmd
cp tam-kapsama/kur.ps1 build/CRT-uiaccess.exe $P/dosyalar/
rm -f ../dist/release/CRT-TV-Filter-Windows.zip
(cd $P && zip -qr ../release/CRT-TV-Filter-Windows.zip .)
unzip -l ../dist/release/CRT-TV-Filter-Windows.zip
