# CRT TV Filter

Ekranının tamamını eski bir tüplü (CRT) televizyon gibi gösteren bir filtre. macOS, Windows ve Linux'ta çalışır.

*Turns your whole screen into an old CRT TV: curvature, scanlines, RGB shadow mask, flicker, bloom, noise and more. Runs on macOS, Windows and Linux.*

## İndir
[Releases](../../releases) sayfasından sistemine uygun dosyayı indir:

| Sistem | Dosya | Kullanım |
|---|---|---|
| macOS 14+ (Apple Silicon) | `CRT-TV-Filter-macOS.zip` | Zip'i aç ve `CRT.app`'i Uygulamalar klasörüne sürükle. İlk açılışta sağ tık → **Aç**. Ekran Kaydı iznini ver. |
| Windows 10 (2004+) / 11 | `CRT-TV-Filter-Windows.exe` | Çift tıkla. SmartScreen uyarısında **Ek bilgi → Yine de çalıştır**'ı seç. |
| Linux x86_64 / ARM64 | `CRT-TV-Filter-Linux-*.tar.gz` | Arşivi aç ve `./kur.sh` çalıştır. Sonra menüden **CRT Filtresi**'ni aç. |

## Özellikler
- **Kavis:** ekran tüp gibi bükülür, köşeler yuvarlanır, kenarlar kararır (vinyet).
- **Görüntü:** piksellenme, tarama çizgileri, RGB gölge maskesi, renk sapması, parlama (bloom), parlaklık ve doygunluk ayarı.
- **Analog kusurlar:** hızı ayarlanabilen titreme, parazit, yuvarlanan parlak bant ve sinyal kayması.
- **Monokrom fosfor:** yeşil, kehribar veya beyaz.
- **Hazır ayarlar:** Hafif, Standart TV, Atari Salonu, Eski Bozuk TV, Yeşil Fosfor Monitör ve Kehribar Monitör.
- **Sıfırlama:** her ayarın yanında onu Standart TV değerine döndüren bir ↺ düğmesi, bir de **Tümünü sıfırla** düğmesi var.
- **Doğru imleç:** görüntü bükülünce imleç de onunla birlikte bükülerek çizilir. Tıkladığın yer, gördüğün yerle aynıdır.
- **Performans:** isteğe bağlı 30 FPS modu güç tüketimini ve ısıyı azaltır.
- **Kısayol:** aç/kapat için macOS'ta **⌃⌥⌘C**, Windows ve Linux'ta **Ctrl+Alt+Shift+C**.

## Nasıl çalışıyor

| | Yakalama | Çizim | Kaplama |
|---|---|---|---|
| macOS | ScreenCaptureKit | Metal | Tıklamaları geçiren, en üstte duran pencere (özel Space ile masaüstü geçişlerinde de görünür) |
| Windows | DXGI Desktop Duplication | Direct3D 11 / HLSL | `WDA_EXCLUDEFROMCAPTURE` ile kendini yakalamayan, tıklamaları geçiren pencere |
| Linux X11 | XComposite (pencere pencere) | OpenGL / GLSL | Override-redirect, giriş şekli boş kaplama |
| Linux GNOME Wayland | — | GNOME Shell eklentisi (Clutter efekti) | — |
| Linux Hyprland | — | Hyprland `screen_shader` | — |

Shader'ın üç sürümü birbirinin aynısıdır: Metal, HLSL ve GLSL. Linux'taki bütün arka uçlar ortak `linux/shared/crt_core.glsl` dosyasını kullanır.

## Kaynaktan derleme
- **macOS:** `macos/build.sh` (Xcode komut satırı araçları gerekir).
- **Windows:** `windows/build-msvc.bat`, CMake ya da Mac/Linux'tan `windows/build-mingw.sh` ile.
- **Linux:** `linux/install.sh`.

Ayrıntılar her klasörün kendi README dosyasında.

## Bilinen sınırlamalar
- **Köşeler:** bükme açıkken ekranın en köşesindeki içerik görüntünün dışına taşar. Kavisi azaltınca geri gelir.
- **Windows:** özel tam ekran (exclusive fullscreen) oyunlarda filtre görünmez. Oyunu kenarlıksız pencere modunda çalıştırırsan görünür.
- **Linux:** KDE Plasma Wayland ve Sway desteklenmiyor. Bu masaüstlerinde X11 oturumunu kullan.
- **Test durumu:**
  - macOS: günlük kullanımda.
  - Linux X11: sanal bir ortamda test edildi.
  - Windows, GNOME ve Hyprland: henüz gerçek bir donanımda test edilmedi.

Hata bildirimleri ve katkılar memnuniyetle karşılanır.

## Lisans
MIT
