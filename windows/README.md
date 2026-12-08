# CRT Filtresi (Windows)

macOS sürümüyle aynı uygulama: ekranı kavisli, tarama çizgili, titreyen eski bir CRT televizyon gibi gösterir. Ayarlar, hazır ayarlar ve ↺ sıfırlama düğmeleri de aynı.

## Gereksinimler
- Windows 10 sürüm 2004 (Mayıs 2020) veya daha yeni bir sürüm, ya da Windows 11. Filtrenin kendi görüntüsünü tekrar yakalamaması için `WDA_EXCLUDEFROMCAPTURE` gerekiyor.
- DirectX 11 destekleyen bir ekran kartı.

## Derleme
**Visual Studio ile:** "x64 Native Tools Command Prompt" penceresini aç ve şunu çalıştır:
```
build-msvc.bat
```
**CMake ile:**
```
cmake -B build -G "Visual Studio 17 2022"
cmake --build build --config Release
```
**Mac veya Linux'tan çapraz derleme:**
```bash
brew install mingw-w64
```
```bash
./build-mingw.sh
```
Çıktı `build/CRT.exe` olur. Tek dosyadır, kurulum gerekmez.

## Kullanım
- `CRT.exe` açılınca simgesi görev çubuğundaki bildirim alanına (saatin yanına) yerleşir ve filtre açılır.
- **Ctrl+Alt+Shift+C** filtreyi açıp kapatır. Mac'teki ⌃⌥⌘C kısayolunun karşılığıdır.
- Simgeye sağ tıklayınca menü çıkar: CRT Filtresi, Hazır Ayarlar, Ayarlar…, Çıkış.
- Ayarlar penceresindeki her ayarın yanında bir ↺ düğmesi var. Bu düğme o ayarı "Standart TV" değerine döndürür. "Tümünü sıfırla" ise hepsini birden döndürür.
- **30 FPS modu** elle açılıp kapatılır. Güç tüketimini ve ısıyı azaltır.
- **Kalite** seçeneği: Hızlı mod, yüksek DPI ekranlarda (%150, %200) yarım çözünürlükte çizer. Tam mod, ekranın gerçek çözünürlüğünde çizer ama daha yavaştır.
- Ayarlar `%APPDATA%\CRT\settings.ini` dosyasında, kayıtlar `%LOCALAPPDATA%\CRT\CRT.log` dosyasında tutulur.

## Nasıl çalışıyor
- Masaüstü görüntüsü DXGI Desktop Duplication ile alınır. Gecikme 1 kareden azdır.
- Direct3D 11 ve HLSL shader kullanılır. Shader, Mac'teki Metal shader'ın birebir karşılığıdır.
- Filtre, her monitörde tıklamaları geçiren ve her zaman en üstte duran bir pencereye çizilir.
- **Görüntüyü bük** açıkken gerçek imleç gizlenir ve imleç görüntüyle aynı şekilde bükülerek yeniden çizilir. Bu sayede ekranda tek ve doğru konumda bir imleç görünür. Bunun için sistem imleçleri geçici olarak boş imleçle değiştirilir. Çıkışta senin imleç şeman geri yüklenir.
- Windows'ta macOS'taki gibi masaüstü (Space) geçiş animasyonu olmadığı için o sorun burada yok.

## Bilinen sınırlamalar
- **Özel tam ekran (exclusive fullscreen) oyunlar** ekranı doğrudan sürer, bu yüzden filtre görünmez. Oyunu "Kenarlıksız pencere" (borderless) modunda çalıştırırsan filtre görünür.
- Başlat menüsü, Alt+Tab ve bazı sistem pencereleri, normal pencerelerin üstündeki özel bir katmanda çizilir. Bu ekranlar birkaç kare filtresiz görünebilir.
- UAC (yönetici izni) ekranı ve kilit ekranı güvenli masaüstünde çalışır, orada filtre olmaz.
- Uygulama çökerse imleç görünmez kalabilir. Bu durumda uygulamayı yeniden açıp kapatmak imleci düzeltir. Ayarlar → Fare → İşaretçiler'den şemayı yeniden seçmek de işe yarar.
- Bu sürüm Mac'te yazıldı. Gerçek bir Windows makinesinde henüz test edilmedi, ilk denemede küçük düzeltmeler gerekebilir.
