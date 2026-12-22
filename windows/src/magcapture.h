// Ekran paylaşımında görünen yakalama yolu (Windows Büyüteç API'si).
//
// DXGI ile yakalarken kendi penceremizi ancak "her yakalamadan gizle" diyerek dışarıda bırakabiliyoruz;
// o zaman Discord/OBS de filtreyi göremiyor. Büyüteç API'si ise yalnızca BİZİM yakalamamızdan hariç
// tutulacak pencere listesi alır: filtre gerçek ekranın parçası gibi paylaşımda ve ekran görüntüsünde çıkar.
// Yalnızca ana ekranda güvenilir çalışır. Tüm çağrılar aynı thread'den yapılmalıdır.
#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

class MagCapture {
public:
    ~MagCapture();
    bool Init(HWND exclude, RECT source);
    /// source dikdörtgenini yakalar (çıktımız hariç). Satırlar boşluksuz, width*height piksel
    bool Grab(std::vector<uint32_t>& out, int& width, int& height);
private:
    HMODULE dll_ = nullptr;
    HWND host_ = nullptr, mag_ = nullptr;
    RECT source_{};
};

/// Büyüteç verisinin kanal sırası/yönü belgelerde kesin değil: GDI ile alınan referansla karşılaştırıp bulur.
/// Filtre henüz görünmüyorken çağrılmalı. false: veri kullanılamaz (ör. tamamen siyah)
bool CalibrateMagFrame(const std::vector<uint32_t>& frame, int w, int h, RECT source, bool& swapRB, bool& flipY);
void FixMagFrame(std::vector<uint32_t>& frame, int w, int h, bool swapRB, bool flipY);
