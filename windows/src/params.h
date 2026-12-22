// CRT filtresi - Windows sürümü: ayarlar, hazır ayarlar, kalıcı kayıt
// macOS sürümündeki Settings.swift ile birebir aynı değerler.
#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <cstdio>
#include <cmath>

struct CRTParams {
    double curvature    = 0.35;
    double scanline     = 0.45;
    double mask         = 0.30;
    double pixelSize    = 1.0;
    double flicker      = 0.30;
    double vignette     = 0.45;
    double chroma       = 0.30;
    double bloom        = 0.30;
    double noise        = 0.15;
    double brightness   = 1.10;
    double saturation   = 1.05;
    double rollBand     = 0.25;
    double cornerRadius = 0.45;
    double mono         = 0.0;
    int    tint         = 0;     // 0 yeşil, 1 kehribar, 2 beyaz
    double jitter       = 0.0;
    double renderScale  = 1.0;   // 1 = hızlı (yarım çözünürlük), 2 = tam çözünürlük
    double flickerSpeed = 12.0;  // Hz
    bool   warp         = true;  // görüntüyü gerçekten bük (imleç de bükülerek çizilir)
    bool   fps30        = false; // 30 FPS modu
    bool   capturable   = true;  // ana ekranda filtre ekran paylaşımında/görüntüsünde görünsün
    bool   stream       = false; // yayın penceresi (Discord/OBS)
};

enum class Preset { Subtle, Standard, Arcade, Broken, Green, Amber, Count };

inline const wchar_t* PresetName(Preset p) {
    switch (p) {
        case Preset::Subtle:   return L"Hafif";
        case Preset::Standard: return L"Standart TV";
        case Preset::Arcade:   return L"Atari Salonu";
        case Preset::Broken:   return L"Eski Bozuk TV";
        case Preset::Green:    return L"Yeşil Fosfor Monitör";
        case Preset::Amber:    return L"Kehribar Monitör";
        default:               return L"";
    }
}

inline CRTParams PresetParams(Preset pr) {
    CRTParams p;
    switch (pr) {
    case Preset::Subtle:
        p.curvature = 0.15; p.scanline = 0.25; p.mask = 0.15; p.pixelSize = 1;
        p.flicker = 0.15; p.vignette = 0.25; p.chroma = 0.12; p.bloom = 0.15;
        p.noise = 0.05; p.brightness = 1.05; p.rollBand = 0.0; p.cornerRadius = 0.25;
        break;
    case Preset::Standard:
        break;
    case Preset::Arcade:
        p.curvature = 0.55; p.scanline = 0.70; p.mask = 0.55; p.pixelSize = 3;
        p.flicker = 0.25; p.vignette = 0.55; p.chroma = 0.35; p.bloom = 0.55;
        p.noise = 0.10; p.brightness = 1.25; p.saturation = 1.25; p.rollBand = 0.1;
        p.cornerRadius = 0.6;
        break;
    case Preset::Broken:
        p.curvature = 0.65; p.scanline = 0.6; p.mask = 0.4; p.pixelSize = 2;
        p.flicker = 0.9; p.flickerSpeed = 7; p.vignette = 0.8; p.chroma = 0.9; p.bloom = 0.4;
        p.noise = 0.6; p.brightness = 1.15; p.saturation = 0.75; p.rollBand = 0.9;
        p.cornerRadius = 0.7; p.jitter = 0.6;
        break;
    case Preset::Green:
        p.curvature = 0.45; p.scanline = 0.6; p.mask = 0.0; p.pixelSize = 2;
        p.bloom = 0.6; p.mono = 1.0; p.tint = 0; p.chroma = 0.0; p.brightness = 1.2;
        break;
    case Preset::Amber:
        p.curvature = 0.45; p.scanline = 0.6; p.mask = 0.0; p.pixelSize = 2;
        p.bloom = 0.6; p.mono = 1.0; p.tint = 1; p.chroma = 0.0; p.brightness = 1.2;
        break;
    default: break;
    }
    return p;
}

/// Sıfırlama düğmelerinin döndüğü temel ayar: Standart TV
inline const CRTParams& BaseParams() {
    static CRTParams b = PresetParams(Preset::Standard);
    return b;
}

inline void TintRGB(int tint, float out[3]) {
    switch (tint) {
        case 0:  out[0] = 0.25f; out[1] = 1.0f;  out[2] = 0.35f; break;
        case 1:  out[0] = 1.0f;  out[1] = 0.68f; out[2] = 0.15f; break;
        default: out[0] = 0.92f; out[1] = 0.95f; out[2] = 1.0f;  break;
    }
}

// --- Kalıcı kayıt: %APPDATA%\CRT\settings.ini ---
inline std::wstring SettingsDir() {
    wchar_t path[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path);
    std::wstring dir = std::wstring(path) + L"\\CRT";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
inline std::wstring SettingsPath() { return SettingsDir() + L"\\settings.ini"; }

#define CRT_WSTR2(s) L##s
#define CRT_WSTR(n) CRT_WSTR2(#n)

#define CRT_PARAM_LIST(X) \
    X(curvature) X(scanline) X(mask) X(pixelSize) X(flicker) X(vignette) X(chroma) X(bloom) \
    X(noise) X(brightness) X(saturation) X(rollBand) X(cornerRadius) X(mono) X(jitter) \
    X(renderScale) X(flickerSpeed)

inline void SaveParams(const CRTParams& p) {
    std::wstring f = SettingsPath();
    wchar_t buf[64];
#define SAVE_D(name) swprintf(buf, 64, L"%.4f", p.name); WritePrivateProfileStringW(L"crt", CRT_WSTR(name), buf, f.c_str());
    CRT_PARAM_LIST(SAVE_D)
#undef SAVE_D
    swprintf(buf, 64, L"%d", p.tint);       WritePrivateProfileStringW(L"crt", L"tint", buf, f.c_str());
    swprintf(buf, 64, L"%d", p.warp ? 1:0); WritePrivateProfileStringW(L"crt", L"warp", buf, f.c_str());
    swprintf(buf, 64, L"%d", p.fps30 ? 1:0);WritePrivateProfileStringW(L"crt", L"fps30", buf, f.c_str());
    swprintf(buf, 64, L"%d", p.capturable ? 1:0);WritePrivateProfileStringW(L"crt", L"capturable", buf, f.c_str());
    swprintf(buf, 64, L"%d", p.stream ? 1:0);WritePrivateProfileStringW(L"crt", L"stream", buf, f.c_str());
}

inline CRTParams LoadParams() {
    CRTParams p;   // eksik alanlar varsayılana düşer
    std::wstring f = SettingsPath();
    wchar_t buf[64];
#define LOAD_D(name) if (GetPrivateProfileStringW(L"crt", CRT_WSTR(name), L"", buf, 64, f.c_str()) > 0) p.name = _wtof(buf);
    CRT_PARAM_LIST(LOAD_D)
#undef LOAD_D
    p.tint  = GetPrivateProfileIntW(L"crt", L"tint", p.tint, f.c_str());
    p.warp  = GetPrivateProfileIntW(L"crt", L"warp", p.warp ? 1 : 0, f.c_str()) != 0;
    p.fps30 = GetPrivateProfileIntW(L"crt", L"fps30", p.fps30 ? 1 : 0, f.c_str()) != 0;
    p.capturable = GetPrivateProfileIntW(L"crt", L"capturable", p.capturable ? 1 : 0, f.c_str()) != 0;
    p.stream = GetPrivateProfileIntW(L"crt", L"stream", p.stream ? 1 : 0, f.c_str()) != 0;
    return p;
}
