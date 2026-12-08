#!/bin/bash
# Kapsayıcı içinde (Ubuntu 22.04): derle ve dağıtım paketini oluştur → /out/CRT-Linux-<arch>.tar.gz
set -e
ARCH=$(uname -m)
rm -rf /build && cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build /build -j4 2>&1 | grep -E "error|warning" || true
strip /build/crt
P=/tmp/CRT-Linux-$ARCH
rm -rf $P && mkdir -p $P/gnome-extension
cp /build/crt /src/package/kur.sh /src/package/kaldir.sh /src/package/BENIOKU.txt /src/data/crt-filter.svg /src/data/crt.desktop $P/
cp -r /src/gnome-extension/crt@local.crtfilter $P/gnome-extension/
cp /src/shared/crt_core.glsl $P/gnome-extension/crt@local.crtfilter/
glib-compile-schemas $P/gnome-extension/crt@local.crtfilter/schemas
chmod +x $P/crt $P/kur.sh $P/kaldir.sh
tar -C /tmp -czf /out/CRT-Linux-$ARCH.tar.gz CRT-Linux-$ARCH
echo "paket: CRT-Linux-$ARCH.tar.gz ($(du -h /out/CRT-Linux-$ARCH.tar.gz | cut -f1)), glibc gereksinimi: $(objdump -T /build/crt | grep -o 'GLIBC_[0-9.]*' | sort -V | tail -1)"
