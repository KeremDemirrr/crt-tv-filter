#!/bin/bash
# Kapsayıcı içinde: derle, Xvfb'de çalıştır, ekran görüntüleri al
set -e
OUT=/out
rm -rf /build && cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release > $OUT/cmake.log 2>&1 || { cat $OUT/cmake.log; exit 1; }
cmake --build /build -j4 2>&1 | grep -E "error|warning|Error" > $OUT/build.log || true
test -x /build/crt || { echo "DERLEME BAŞARISIZ"; cat $OUT/build.log; exit 1; }
echo "DERLEME OK"; cat $OUT/build.log | head -30

export DISPLAY=:99 LIBGL_ALWAYS_SOFTWARE=1 XDG_SESSION_TYPE=x11 HOME=/root
Xvfb :99 -screen 0 1280x800x24 +extension Composite +extension RANDR +extension GLX -nolisten tcp &
sleep 2
xsetroot -solid '#3060a0'
# İçerik: renkli terminaller ve bir test deseni
xterm -geometry 70x20+40+40 -bg '#202020' -fg '#e0e0e0' -e bash -c 'for i in $(seq 1 200); do echo "Satır $i - CRT filtre testi ABCDEFGHIJ 0123456789"; sleep 0.05; done; sleep 999' &
xterm -geometry 50x15+640+380 -bg '#a03030' -fg white -e bash -c 'echo KIRMIZI PENCERE; sleep 999' &
xeyes -geometry 200x150+900+60 &
sleep 2
import -window root $OUT/0_once.png
dbus-run-session -- /build/crt > $OUT/crt_stdout.log 2>&1 &
CRT=$!
sleep 4
xdotool mousemove 400 300; sleep 0.7
import -window root $OUT/1_filtre.png
# Köşeye yakın imleç (bükülme en fazla)
xdotool mousemove 60 50; sleep 0.7
import -window root $OUT/2_kose_imlec.png
# Pencere taşı: yeni içerik filtreye yansıyor mu
xdotool search --class xterm | tail -1 | xargs -I{} xdotool windowmove {} 200 450; sleep 0.8
import -window root $OUT/3_pencere_tasindi.png
# Hazır ayar değiştir (dosya üzerinden, çalışan kopya izliyor)
/build/crt --preset 4; sleep 1
import -window root $OUT/4_yesil_preset.png
# Kısayol ile kapat / aç
xdotool key ctrl+alt+shift+c; sleep 1
import -window root $OUT/5_kapali.png
xdotool key ctrl+alt+shift+c; sleep 1.5
import -window root $OUT/6_tekrar_acik.png
# İmleç gizli mi (XFixes) – kapalıyken görünür olmalı
/build/crt --preset 1; sleep 1
kill -TERM $CRT; sleep 1.5
ps -p $CRT >/dev/null && echo "UYARI: crt SIGTERM ile kapanmadı" || echo "crt temiz kapandı"
import -window root $OUT/7_cikis_sonrasi.png
cp /root/.cache/crt/crt.log $OUT/crt.log 2>/dev/null || true
cp /root/.config/crt/settings.ini $OUT/settings.ini 2>/dev/null || true
echo BİTTİ
