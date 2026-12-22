# CRT TV Filter

Ekranının tamamını eski bir tüplü (CRT) televizyon gibi gösteren bir filtre. macOS ve Windows'ta çalışır.

*Turns your whole screen into an old CRT TV: curvature, scanlines, RGB shadow mask, flicker, bloom, noise and more. Runs on macOS and Windows.*

## İndir
[Releases](../../releases) sayfasından sistemine uygun dosyayı indir:

| Sistem | Dosya | Kullanım |
|---|---|---|
| macOS 14+ (Apple Silicon) | `CRT-TV-Filter-macOS.zip` | Zip'i aç ve `CRT.app`'i Uygulamalar klasörüne sürükle. İlk açılışta sağ tık → **Aç**. Ekran Kaydı iznini ver. |
| Windows 10 (2004+) / 11 | `CRT-TV-Filter-Windows.zip` | Zip'i çıkar, `CRT-TV-Filter.exe`'ye çift tıkla. SmartScreen uyarısında **Ek bilgi → Yine de çalıştır**'ı seç. |

## Özellikler
- **Kavis:** ekran tüp gibi bükülür, köşeler yuvarlanır, kenarlar kararır (vinyet).
- **Görüntü:** piksellenme, tarama çizgileri, RGB gölge maskesi, renk sapması, parlama (bloom), parlaklık ve doygunluk ayarı.
- **Analog kusurlar:** hızı ayarlanabilen titreme, parazit, yuvarlanan parlak bant ve sinyal kayması.
- **Monokrom fosfor:** yeşil, kehribar veya beyaz.
- **Hazır ayarlar:** Hafif, Standart TV, Atari Salonu, Eski Bozuk TV, Yeşil Fosfor Monitör ve Kehribar Monitör.
- **Sıfırlama:** her ayarın yanında onu Standart TV değerine döndüren bir ↺ düğmesi, bir de **Tümünü sıfırla** düğmesi var.
- **Doğru imleç:** görüntü bükülünce imleç de onunla birlikte bükülerek çizilir. Tıkladığın yer, gördüğün yerle aynıdır.
- **Performans:** isteğe bağlı 30 FPS modu güç tüketimini ve ısıyı azaltır.
- **Kısayol:** aç/kapat için macOS'ta **⌃⌥⌘C**, Windows'ta **Ctrl+Alt+Shift+C**.

## Windows: Discord / OBS yayını ve Başlat menüsü
- **Yayın:** simge menüsünden **Yayın Penceresi**'ni aç ve Discord'da "Uygulamalar" altından **CRT TV Filter - Yayın**'ı seç. "Tüm ekran" paylaşımında filtre görünmez. Pencere paylaşımında oyun sesi aktarılmaz.
- **Başlat menüsü, arama, Alt+Tab:** bunların da filtrelenmesi için zip içindeki `tam-kapsama/kur.cmd` dosyasını çalıştır. Yönetici izni ister ve bilgisayarına yerel bir sertifika ekler; ayrıntı `kur.ps1` içinde.

## Nasıl çalışıyor

| | Yakalama | Çizim | Kaplama |
|---|---|---|---|
| macOS | ScreenCaptureKit | Metal | Tıklamaları geçiren, en üstte duran pencere (özel Space ile masaüstü geçişlerinde de görünür) |
| Windows | DXGI Desktop Duplication | Direct3D 11 / HLSL | `WDA_EXCLUDEFROMCAPTURE` ile kendini yakalamayan, tıklamaları geçiren pencere |

Shader'ın iki sürümü (Metal ve HLSL) birbirinin aynısıdır.

## Kaynaktan derleme
- **macOS:** `macos/build.sh` (Xcode komut satırı araçları gerekir).
- **Windows:** `windows/build-msvc.bat`, CMake ya da Mac/Linux'tan `windows/build-mingw.sh` ile.

Ayrıntılar her klasörün kendi README dosyasında.

## Bilinen sınırlamalar
- **Köşeler:** bükme açıkken ekranın en köşesindeki içerik görüntünün dışına taşar. Kavisi azaltınca geri gelir.
- **Windows:** özel tam ekran (exclusive fullscreen) oyunlarda filtre görünmez. Oyunu kenarlıksız pencere modunda çalıştırırsan görünür.
- **Windows HDR:** HDR açıkken renkler soluk ya da fazla parlak görünebilir.
- **Test durumu:**
  - macOS: günlük kullanımda.
  - Windows: 1.1.0'daki düzeltmeler henüz gerçek bir donanımda test edilmedi.

Hata bildirimleri ve katkılar memnuniyetle karşılanır.

## Lisans
MIT
