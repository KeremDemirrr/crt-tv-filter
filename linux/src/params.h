// CRT filtresi - Linux sürümü: ayarlar, hazır ayarlar, kalıcı kayıt
// macOS (Settings.swift) ve Windows (params.h) sürümleriyle birebir aynı değerler.
//
// Ayar dosyası (~/.config/crt/settings.ini) aynı zamanda iletişim kanalıdır:
// uygulama, GNOME eklentisi ve "crt --toggle" hepsi bu dosyayı okur/yazar.
#pragma once
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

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
};

enum class Preset { Subtle, Standard, Arcade, Broken, Green, Amber, Count };

inline const char* PresetName(Preset p) {
    switch (p) {
        case Preset::Subtle:   return "Hafif";
        case Preset::Standard: return "Standart TV";
        case Preset::Arcade:   return "Atari Salonu";
        case Preset::Broken:   return "Eski Bozuk TV";
        case Preset::Green:    return "Yeşil Fosfor Monitör";
        case Preset::Amber:    return "Kehribar Monitör";
        default:               return "";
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

// --- Kalıcı kayıt ---
inline std::string ConfigDir() {
    const char* x = getenv("XDG_CONFIG_HOME");
    std::string base = (x && *x) ? x : std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.config";
    std::string dir = base + "/crt";
    mkdir(base.c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    return dir;
}
inline std::string SettingsPath() { return ConfigDir() + "/settings.ini"; }

#define CRT_PARAM_LIST(X) \
    X(curvature) X(scanline) X(mask) X(pixelSize) X(flicker) X(vignette) X(chroma) X(bloom) \
    X(noise) X(brightness) X(saturation) X(rollBand) X(cornerRadius) X(mono) X(jitter) \
    X(renderScale) X(flickerSpeed)

/// Dosya içeriği (karşılaştırma için de kullanılır: kendi yazdığımız değişikliği tekrar okumayalım)
inline std::string SerializeParams(const CRTParams& p, bool enabled) {
    std::string s = "[crt]\n";
    char buf[96];
#define SAVE_D(name) snprintf(buf, sizeof buf, #name "=%.4f\n", p.name); s += buf;
    CRT_PARAM_LIST(SAVE_D)
#undef SAVE_D
    snprintf(buf, sizeof buf, "tint=%d\nwarp=%d\nfps30=%d\nenabled=%d\n", p.tint, p.warp ? 1 : 0, p.fps30 ? 1 : 0, enabled ? 1 : 0);
    s += buf;
    return s;
}

/// Atomik yazma (geçici dosya + rename), fsync yok: kaydırıcı sürüklerken disk beklemesin
inline bool WriteSettingsFile(const std::string& text) {
    std::string path = SettingsPath(), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return false;
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    return rename(tmp.c_str(), path.c_str()) == 0;
}

inline std::string ReadSettingsFile() {
    std::string s;
    FILE* f = fopen(SettingsPath().c_str(), "r");
    if (!f) return s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

/// Eksik/bozuk alanlar varsayılana düşer
inline CRTParams ParseParams(const std::string& text, bool* enabled = nullptr) {
    std::map<std::string, std::string> kv;
    size_t i = 0;
    while (i < text.size()) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(i, e - i);
        size_t eq = line.find('=');
        if (eq != std::string::npos) kv[line.substr(0, eq)] = line.substr(eq + 1);
        i = e + 1;
    }
    CRTParams p;
    auto num = [&](const char* k, double& out) {
        auto it = kv.find(k);
        if (it != kv.end()) { char* end; double v = strtod(it->second.c_str(), &end); if (end != it->second.c_str() && std::isfinite(v)) out = v; }
    };
#define LOAD_D(name) num(#name, p.name);
    CRT_PARAM_LIST(LOAD_D)
#undef LOAD_D
    double t = p.tint, w = p.warp, f = p.fps30, en = 1;
    num("tint", t); num("warp", w); num("fps30", f); num("enabled", en);
    p.tint = (int)t < 0 || (int)t > 2 ? 0 : (int)t;
    p.warp = w != 0; p.fps30 = f != 0;
    if (enabled) *enabled = en != 0;
    return p;
}
