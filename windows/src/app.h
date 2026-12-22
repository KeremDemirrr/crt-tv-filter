// Uygulama genelinde paylaşılan durum: ayarlar (thread-safe), imleç, günlük
#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include "params.h"

// --- Ayarlar ---
CRTParams GetParams(uint64_t* version = nullptr);   // çizim thread'leri buradan okur
void SetParams(const CRTParams& p);                 // değişince kaydeder, sürümü artırır
double NowSeconds();

// Çizim thread'lerinden ana pencereye gönderilen mesajlar
#define WM_CRT_PARAMS   (WM_APP + 2)
#define WM_CRT_REBUILD  (WM_APP + 3)   // ekran kartı sıfırlandı
#define WM_CRT_FAILED   (WM_APP + 4)   // lParam: new std::wstring (hata metni)
#define WM_CRT_SHOW     (WM_APP + 5)   // ikinci kez açıldı: ayarları göster
#define WM_CRT_STREAMOFF (WM_APP + 6)  // yayın penceresi kapatıldı

// --- Yazılım imleci ---
struct CursorImage {
    uint64_t id = 0;               // görüntü değişince artar
    int width = 0, height = 0;
    int hotX = 0, hotY = 0;
    std::vector<uint32_t> bgra;    // önceden çarpılmış (premultiplied) alfa, üstten alta
};

/// İmleç bükülerek çizilecekse true (filtre açık ve "Görüntüyü bük" açık)
bool SoftwareCursorActive();
HCURSOR CurrentCursorHandle();   // imleç şekli değişti mi (ok → el → I-beam) diye bakmak için
/// Ekrandaki imlecin şu anki görüntüsü (sistem imleçleri gizliyken orijinal kopyasından)
std::shared_ptr<const CursorImage> CurrentCursorImage();

// --- Günlük: %LOCALAPPDATA%\CRT\CRT.log ---
void Log(const wchar_t* fmt, ...);
