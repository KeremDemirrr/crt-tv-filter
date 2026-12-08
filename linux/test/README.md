# Linux testi (Docker)
Ubuntu 24.04 kapsayıcısında derler, sanal X ekranında (Xvfb + Mesa llvmpipe) çalıştırıp ekran görüntüleri alır.
```bash
docker build -t crt-test linux/test
mkdir -p /tmp/crt-out
docker run --rm -v "$PWD/linux:/src:ro" -v "$PWD/linux/test:/t:ro" -v /tmp/crt-out:/out crt-test bash /t/shaders.sh
docker run --rm -v "$PWD/linux:/src:ro" -v "$PWD/linux/test:/t:ro" -v /tmp/crt-out:/out crt-test bash /t/run.sh
```
