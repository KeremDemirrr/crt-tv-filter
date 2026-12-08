// Ekrana filtreyi uygulayan katman. Linux'ta masaüstüne göre farklı yol gerekir:
//   X11      : pencereleri XComposite ile yakalayıp tıklamaları geçiren bir kaplamada çizeriz
//   GNOME    : (Wayland) GNOME Shell eklentisi efekti doğrudan masaüstüne uygular
//   Hyprland : derleyicinin kendi "screen_shader" özelliği
#pragma once
#include <string>

class Backend {
public:
    virtual ~Backend() {}
    virtual const char* Name() const = 0;
    /// Bir kez çağrılır (kısayol kaydı vb.). false → err kullanıcıya gösterilir
    virtual bool Start(std::string& err) = 0;
    /// Ana thread. Açılamazsa false döner ve hatayı kendisi gösterir
    virtual bool SetEnabled(bool on) = 0;
    /// Ana thread: ayarlar değişti
    virtual void ParamsChanged() {}
    virtual void Shutdown() = 0;
    /// Ayarlar penceresinde hangi seçenekler anlamlı
    virtual bool SupportsQuality() const { return false; }
    virtual bool SupportsFps30() const { return false; }
    /// Kendi tepsi/kısayol arayüzü var mı (GNOME eklentisinin panel menüsü)
    virtual bool HasOwnUI() const { return false; }
};

Backend* CreateX11Backend();
Backend* CreateHyprlandBackend();
Backend* CreateGnomeBackend();
