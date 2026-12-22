// Yazılım imleci (Windows)
//
// Görüntü bükülünce gerçek imleç ile ekranda gördüğün içerik ayrışır. macOS sürümündeki gibi:
// gerçek imleci gizle, imleci içerikle aynı bükülmeden geçirerek kendimiz çiz.
// Windows'ta arka plandaki bir uygulamanın imleci gizlemesinin tek yolu sistem imleçlerini
// (ok, el, I-beam...) geçici olarak boş imleçle değiştirmek. Orijinallerin kopyalarını tutup
// ekrandaki imlecin hangisi olduğunu bulup onu çiziyoruz. Çıkışta (ve çökme sonrası açılışta)
// kullanıcının imleç şeması SPI_SETCURSORS ile geri yüklenir.
#include "app.h"
#include "cursor.h"
#include <map>
#include <mutex>
#include <atomic>

static std::mutex g_curMutex;
static std::atomic<bool> g_hidden{false};
static std::map<HCURSOR, HCURSOR> g_originals;   // sistemin paylaşılan imleç tutamacı → orijinal kopyası
static std::shared_ptr<CursorImage> g_image;
static HCURSOR g_imageFor = nullptr;
static uint64_t g_nextId = 1;

static const int kSystemCursors[] = {
    32512 /*NORMAL*/, 32513 /*IBEAM*/, 32514 /*WAIT*/, 32515 /*CROSS*/, 32516 /*UP*/,
    32642 /*SIZENWSE*/, 32643 /*SIZENESW*/, 32644 /*SIZEWE*/, 32645 /*SIZENS*/, 32646 /*SIZEALL*/,
    32648 /*NO*/, 32649 /*HAND*/, 32650 /*APPSTARTING*/, 32651 /*HELP*/, 32671 /*PIN*/, 32672 /*PERSON*/
};

static HCURSOR MakeBlankCursor() {
    BYTE andMask[32 * 4], xorMask[32 * 4];
    memset(andMask, 0xFF, sizeof(andMask));   // tamamen şeffaf
    memset(xorMask, 0x00, sizeof(xorMask));
    return CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andMask, xorMask);
}

void RestoreSystemCursors() {
    // Kullanıcının seçtiği imleç şemasını yeniden yükler (güvenli: gizli değilken de çağrılabilir)
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
}

void SetSystemCursorsHidden(bool hide) {
    std::lock_guard<std::mutex> lock(g_curMutex);
    if (hide == g_hidden) return;
    if (hide) {
        // Önce orijinallerin kopyasını al (her seferinde taze: kullanıcı imleç temasını değiştirmiş olabilir)
        RestoreSystemCursors();
        for (auto& kv : g_originals) DestroyCursor(kv.second);
        g_originals.clear();
        g_image = nullptr; g_imageFor = nullptr;
        for (int id : kSystemCursors) {
            HCURSOR shared = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
            if (shared && !g_originals.count(shared)) {
                HCURSOR copy = (HCURSOR)CopyImage(shared, IMAGE_CURSOR, 0, 0, 0);
                if (copy) g_originals[shared] = copy;
            }
        }
        for (int id : kSystemCursors) SetSystemCursor(MakeBlankCursor(), id);   // SetSystemCursor tutamacı sahiplenir
        g_hidden = true;
        Log(L"sistem imleçleri gizlendi (%d kopya)", (int)g_originals.size());
    } else {
        RestoreSystemCursors();
        g_hidden = false;
        Log(L"sistem imleçleri geri yüklendi");
    }
}

bool SoftwareCursorActive() { return g_hidden; }

HCURSOR CurrentCursorHandle() {
    CURSORINFO ci = { sizeof(CURSORINFO) };
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) return nullptr;
    return ci.hCursor;
}

// HCURSOR → önceden çarpılmış BGRA
static std::shared_ptr<CursorImage> Extract(HCURSOR cur) {
    ICONINFO ii = {};
    if (!GetIconInfo(cur, &ii)) return nullptr;
    auto img = std::make_shared<CursorImage>();
    img->hotX = ii.xHotspot;
    img->hotY = ii.yHotspot;

    HDC dc = GetDC(nullptr);
    BITMAP bm = {};
    if (ii.hbmColor) {
        GetObjectW(ii.hbmColor, sizeof(bm), &bm);
        int w = bm.bmWidth, h = bm.bmHeight;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;   // üstten alta
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        std::vector<uint32_t> px(w * h), mask(w * h);
        GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
        bool hasAlpha = false;
        for (uint32_t v : px) if (v >> 24) { hasAlpha = true; break; }
        if (!hasAlpha && ii.hbmMask) GetDIBits(dc, ii.hbmMask, 0, h, mask.data(), &bi, DIB_RGB_COLORS);
        img->width = w; img->height = h;
        img->bgra.resize(w * h);
        for (int i = 0; i < w * h; i++) {
            uint32_t v = px[i];
            uint32_t a = hasAlpha ? (v >> 24) : ((mask[i] & 0xFFFFFF) ? 0 : 255);
            uint32_t r = ((v >> 16) & 0xFF) * a / 255, g = ((v >> 8) & 0xFF) * a / 255, b = (v & 0xFF) * a / 255;
            img->bgra[i] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    } else if (ii.hbmMask) {
        // Tek renkli imleç: maske yüksekliği 2x (üst yarı AND, alt yarı XOR)
        GetObjectW(ii.hbmMask, sizeof(bm), &bm);
        int w = bm.bmWidth, h = bm.bmHeight / 2;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -(h * 2);
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        std::vector<uint32_t> m(w * h * 2);
        GetDIBits(dc, ii.hbmMask, 0, h * 2, m.data(), &bi, DIB_RGB_COLORS);
        img->width = w; img->height = h;
        img->bgra.resize(w * h);
        std::vector<char> inverted(w * h, 0);
        for (int i = 0; i < w * h; i++) {
            bool andBit = (m[i] & 0xFFFFFF) != 0;
            bool xorBit = (m[i + w * h] & 0xFFFFFF) != 0;
            if (andBit && !xorBit)       img->bgra[i] = 0;                 // şeffaf
            else if (!andBit && !xorBit) img->bgra[i] = 0xFF000000;        // siyah
            else if (!andBit && xorBit)  img->bgra[i] = 0xFFFFFFFF;        // beyaz
            else { img->bgra[i] = 0xFFFFFFFF; inverted[i] = 1; }           // "ters çevir" (I-beam)
        }
        // Ters çevirmeyi taklit edemiyoruz: beyaz çiz, siyah dış çizgi ekle (her zeminde görünsün)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (img->bgra[y * w + x] != 0) continue;
                bool edge = (x > 0 && inverted[y * w + x - 1]) || (x + 1 < w && inverted[y * w + x + 1]) ||
                            (y > 0 && inverted[(y - 1) * w + x]) || (y + 1 < h && inverted[(y + 1) * w + x]);
                if (edge) img->bgra[y * w + x] = 0xFF000000;
            }
    }
    ReleaseDC(nullptr, dc);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (img->width == 0) return nullptr;
    return img;
}

std::shared_ptr<const CursorImage> CurrentCursorImage() {
    CURSORINFO ci = { sizeof(CURSORINFO) };
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return nullptr;
    std::lock_guard<std::mutex> lock(g_curMutex);
    if (ci.hCursor == g_imageFor && g_image) return g_image;
    // Sistem imleci ise (artık boş) orijinal kopyasını çiz; uygulamaya özel imleçleri olduğu gibi al
    auto it = g_originals.find(ci.hCursor);
    // Uygulamaya özel imleç (oyun, özel çizim aracı...): onu gizleyemiyoruz, gerçek imleç zaten
    // görünüyor. Biz de çizersek iki imleç olur; o yüzden bu durumda çizmiyoruz.
    if (g_hidden && it == g_originals.end()) { g_image = nullptr; g_imageFor = nullptr; return nullptr; }
    HCURSOR src = it != g_originals.end() ? it->second : ci.hCursor;
    auto img = Extract(src);
    if (!img) return g_image;
    img->id = g_nextId++;
    g_image = img;
    g_imageFor = ci.hCursor;
    return g_image;
}
