# CRT Filtresi (Linux)

macOS ve Windows sürümüyle aynı uygulama. Ekranı kavisli, tarama çizgili ve titreyen eski bir CRT televizyon gibi gösterir. Shader, hazır ayarlar, ↺ sıfırlama düğmeleri, 30 FPS modu ve Ctrl+Alt+Shift+C kısayolu da aynı.

## Hangi masaüstünde nasıl çalışıyor
Linux'ta ekranın tamamına filtre uygulamanın herkes için ortak bir yolu yok. Bu yüzden masaüstüne göre üç farklı yol var. Uygulama hangisini kullanacağını kendisi seçiyor:

| Oturum | Nasıl | Notlar |
|---|---|---|
| **X11** (KDE, XFCE, Cinnamon, MATE, i3, GNOME on Xorg…) | Uygulama pencereleri kendisi yakalar, tıklamaları geçiren bir kaplamada çizer | Tüm özellikler, Kalite ve 30 FPS dahil |
| **GNOME (Wayland)**: Ubuntu ve Fedora'nın varsayılanı | GNOME Shell eklentisi efekti doğrudan masaüstüne uygular | Aç/kapat üst paneldeki simgeden; Kalite seçeneği yok (her zaman ekranın kendi çözünürlüğü) |
| **Hyprland** | Hyprland'in kendi `screen_shader` özelliği | 30 FPS ve Kalite seçeneği yok (kare hızını Hyprland belirliyor) |
| KDE Plasma (Wayland), Sway ve diğer Wayland ortamları | **Desteklenmiyor**: Wayland buna sadece derleyicinin kendisine izin veriyor | Giriş ekranında oturum türünü "X11 / Xorg" seç |

## Kurulum
```bash
./install.sh
```
Betik eksik paket varsa kurulum komutunu yazar. Ubuntu ve Debian için:
```bash
sudo apt install build-essential cmake pkg-config libgtk-3-dev libx11-dev libxcomposite-dev libxdamage-dev libxfixes-dev libxext-dev libxrandr-dev libgl-dev libayatana-appindicator3-dev
```
Uygulama `~/.local/bin/crt` konumuna kurulur ve menüde "CRT Filtresi" olarak görünür. GNOME'daysan eklenti de kurulur. **Wayland'de eklentinin yüklenmesi için oturumu bir kez kapatıp açman gerekir.**

Kaldırmak için `./uninstall.sh` çalıştır.

## Kullanım
- Menüden **CRT Filtresi**'ni ya da terminalden `crt` komutunu çalıştır. Filtre açılır ve simgesi bildirim alanına yerleşir. GNOME'da simge üst paneldedir.
- **Ctrl+Alt+Shift+C** filtreyi açıp kapatır.
- Simge menüsünde şunlar var: CRT Filtresi, Hazır Ayarlar, Ayarlar…, Çıkış.
- Ayarlar penceresinde her satırın yanında bir ↺ düğmesi var. Bu düğme o ayarı "Standart TV" değerine döndürür. "Tümünü sıfırla" ise hepsini birden döndürür.
- Terminalden de kontrol edebilirsin: `crt --toggle`, `crt --on`, `crt --off`, `crt --preset 2` ve `crt --settings`.
- Ayarlar `~/.config/crt/settings.ini` dosyasında, kayıtlar `~/.cache/crt/crt.log` dosyasında tutulur.

## İmleç (bükme açıkken)
Görüntü bükülünce gerçek imlecin yeri ile ekranda gördüğün içeriğin yeri birbirinden ayrılır. Üç sürümde de çözüm aynı: gerçek imleç gizlenir ve imleç, içerikle birlikte bükülerek yeniden çizilir. Böylece ekranda tek imleç olur ve tıkladığın yer gördüğün yerle aynıdır.
- **X11:** imleç XFixes ile gizlenir. Bu gizleme, uygulamaya özel imleçleri de kapsar, bu yüzden Windows'taki çift imleç sorunu burada yok. X sunucusu gizlemeyi istemci bazında tuttuğu için uygulama çökse bile imleç kendiliğinden geri gelir.
- **GNOME:** eklenti imleci gizleyip kopyasını masaüstünün içine koyar. Bu herhangi bir GNOME sürümünde çalışmazsa güvenli tarafta kalır: bükmeyi kapatır, gerçek imleç görünür kalır.
- **Hyprland:** donanım imleci kapatılır. İmleç görüntünün parçası olarak çizildiği için shader'dan geçip içerikle birlikte bükülür.

## Bilinen sınırlamalar
- **Köşeler:** bükme açıkken ekranın en köşesindeki içerik görüntünün dışına taşar. Bu, Mac ve Windows sürümlerindeki davranışın aynısı. O köşelere tıklamak için kavisi biraz azalt.
- **X11 – ekran görüntüsü ve kayıt:** ekran görüntüleri ve kayıtlar filtreli çıkar, çünkü filtre gerçek bir pencere.
- **X11 – pencere efektleri:** derleyicinin eklediği gölge, bulanıklık gibi efektler filtrenin altında görünmez. Bunun nedeni pencerelerin ham hallerinin birleştirilmesi.
- **X11 – yük:** her pencere yönlendirildiği için tam ekran oyunlarda biraz ek yük olur. Oyunlar ve videolar yine de filtrelenir.
- **GNOME:** tam ekran oyun ve videoların filtreyi atlamaması için "unredirect" kapatılır. Bu, oyunlarda küçük bir performans kaybı demektir. Filtre kapanınca eski haline döner.
- **Hyprland:** uygulama çökerse shader ekranda kalabilir. `hyprctl reload` ya da `crt --off` komutu temizler.
- **Hyprland:** `hyprland.conf` yeniden yüklendiğinde filtre otomatik olarak tekrar uygulanır.
- **Arka plan rengi (X11):** masaüstü arka planı pixmap olarak verilmemişse (örneğin pencere yöneticisi olmayan, sadece `xsetroot -solid` kullanan kurulumlar) boş alanlar siyah görünür. Masaüstü ortamlarında arka plan normal görünür.

## Test durumu
- **X11:** Ubuntu 24.04 kapsayıcısında, sanal X ekranında (Xvfb + Mesa) derlenip çalıştırıldı. Şunlar doğrulandı:
  - Filtre çalışıyor ve kendi çıktısını tekrar işlemiyor.
  - Pencere hareketi filtreye anında yansıyor.
  - İmleç tek ve içerikle aynı yerde çiziliyor.
  - Tıklamalar kaplamadan geçiyor: ayarlar penceresindeki kaydırıcı, ↺ ve onay kutuları filtre açıkken çalışıyor.
  - Kısayolla aç/kapat, hazır ayarlar ve `crt --preset` çalışıyor.
  - İkinci kopya ayarları açtırıyor.
  - SIGTERM ile temiz kapanıyor, kaplama kalmıyor.
  - Yazılım çizicide hız 49 FPS.
- **GNOME ve Hyprland:** shader'lar derleyiciyle doğrulandı (GLSL ES 1.00, GLSL 1.40 ve GLSL ES 3.00). Eklenti ve Hyprland bağlantısı gerçek bir masaüstünde henüz denenmedi.
- **Çoklu monitör:** henüz test edilmedi.
- **Testi tekrar çalıştırmak için:** `test/README.md`.
