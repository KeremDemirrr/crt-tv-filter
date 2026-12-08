// CRT filtresi - Linux sürümü
//
//   crt               filtreyi aç, tepsi simgesi + Ctrl+Alt+Shift+C (zaten çalışıyorsa ayarları gösterir)
//   crt --settings    ayarlar penceresi
//   crt --toggle      aç/kapat         crt --on / --off
//   crt --preset N    hazır ayar (0 Hafif, 1 Standart TV, 2 Atari Salonu, 3 Eski Bozuk TV, 4 Yeşil, 5 Kehribar)
//
// Masaüstüne göre arka uç seçilir: X11, GNOME (Wayland, eklentiyle) veya Hyprland.
#include <gtk/gtk.h>
#include <glib-unix.h>
#include <X11/Xlib.h>
#include <mutex>
#include <memory>
#include <cstdarg>
#include <cstring>
#include <unistd.h>
#include "app.h"
#include "backend.h"
#include "settings_ui.h"
#include "tray.h"

// ---------------------------------------------------------------------------------------------
static std::mutex g_paramsMutex;
static CRTParams g_params;
static uint64_t g_paramsVersion = 1;
static bool g_enabled = false;
static std::string g_lastWritten;     // kendi yazdığımız dosya içeriği (izleyici bunu yok saysın)
static guint g_saveTimer = 0;
static std::unique_ptr<Backend> g_backend;
static GtkApplication* g_app = nullptr;
static bool g_started = false;
static bool g_settingsOnly = false;

CRTParams GetParams(uint64_t* version) {
    std::lock_guard<std::mutex> l(g_paramsMutex);
    if (version) *version = g_paramsVersion;
    return g_params;
}

static void SaveNow() {
    if (g_saveTimer) { g_source_remove(g_saveTimer); g_saveTimer = 0; }
    std::string text = SerializeParams(GetParams(), g_enabled);
    if (text == g_lastWritten) return;
    g_lastWritten = text;
    WriteSettingsFile(text);
}

void SetParams(const CRTParams& p) {
    {
        std::lock_guard<std::mutex> l(g_paramsMutex);
        g_params = p;
        g_paramsVersion++;
    }
    if (g_backend) g_backend->ParamsChanged();
    // Kaydırıcı sürüklenirken diske her adımda yazmayalım (GNOME eklentisi bu dosyayı izliyor, 40 ms yeterince akıcı)
    if (!g_saveTimer)
        g_saveTimer = g_timeout_add(40, [](gpointer) -> gboolean { g_saveTimer = 0; SaveNow(); return G_SOURCE_REMOVE; }, nullptr);
}

bool FilterEnabled() { return g_enabled; }

void SetFilterEnabled(bool on) {
    if (g_backend && on != g_enabled) {
        if (!g_backend->SetEnabled(on)) on = false;
    }
    g_enabled = on;
    Log("filtre %s", on ? "açık" : "kapalı");
    SaveNow();
    TrayUpdate();
}

void PostToMain(std::function<void()> fn) {
    auto* f = new std::function<void()>(std::move(fn));
    g_idle_add([](gpointer d) -> gboolean {
        auto* f = (std::function<void()>*)d;
        (*f)();
        delete f;
        return G_SOURCE_REMOVE;
    }, f);
}

double NowSeconds() { return g_get_monotonic_time() / 1e6; }

static std::mutex g_logMutex;
static std::string LogPath() {
    std::string d = std::string(g_get_user_cache_dir()) + "/crt";
    g_mkdir_with_parents(d.c_str(), 0755);
    return d + "/crt.log";
}
void Log(const char* fmt, ...) {
    char msg[2048];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    GDateTime* now = g_date_time_new_now_local();
    gchar* ts = g_date_time_format(now, "%H:%M:%S.%f");
    std::lock_guard<std::mutex> l(g_logMutex);
    if (FILE* f = fopen(LogPath().c_str(), "a")) { fprintf(f, "%.12s %s\n", ts, msg); fclose(f); }
    g_free(ts);
    g_date_time_unref(now);
}

std::string ExecutablePath() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return "crt";
    buf[n] = 0;
    return buf;
}

void ShowError(const std::string& title, const std::string& text) {
    GtkWidget* d = gtk_message_dialog_new(nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s", title.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text.c_str());
    gtk_window_set_title(GTK_WINDOW(d), "CRT");
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

// ---------------------------------------------------------------------------------------------
// Ayar dosyası başka biri tarafından değişirse (crt --toggle, GNOME paneli, ikinci bir kopya)
static void OnSettingsFileChanged(GFileMonitor*, GFile* file, GFile* other, GFileMonitorEvent ev, gpointer) {
    if (ev != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && ev != G_FILE_MONITOR_EVENT_CREATED &&
        ev != G_FILE_MONITOR_EVENT_MOVED_IN && ev != G_FILE_MONITOR_EVENT_RENAMED) return;
    auto named = [](GFile* f) { if (!f) return false; gchar* b = g_file_get_basename(f); bool r = !strcmp(b, "settings.ini"); g_free(b); return r; };
    if (!named(file) && !named(other)) return;
    std::string text = ReadSettingsFile();
    if (text.empty() || text == g_lastWritten) return;
    g_lastWritten = text;
    bool en = g_enabled;
    CRTParams p = ParseParams(text, &en);
    {
        std::lock_guard<std::mutex> l(g_paramsMutex);
        g_params = p;
        g_paramsVersion++;
    }
    if (g_backend) g_backend->ParamsChanged();
    RefreshSettingsWindow();
    if (en != g_enabled) SetFilterEnabled(en);
}

// ---------------------------------------------------------------------------------------------
static Backend* ChooseBackend(std::string& err) {
    const char* session = getenv("XDG_SESSION_TYPE");
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    bool wayland = (session && !strcmp(session, "wayland")) || getenv("WAYLAND_DISPLAY");
    if (getenv("CRT_BACKEND")) {   // elle seçim: x11, gnome, hyprland
        std::string b = getenv("CRT_BACKEND");
        if (b == "x11") return CreateX11Backend();
        if (b == "gnome") return CreateGnomeBackend();
        if (b == "hyprland") return CreateHyprlandBackend();
    }
    if (getenv("HYPRLAND_INSTANCE_SIGNATURE")) return CreateHyprlandBackend();
    if (wayland && desktop && strstr(desktop, "GNOME")) return CreateGnomeBackend();
    if (wayland) {
        err = std::string("Bu Wayland masaüstünde (") + (desktop ? desktop : "bilinmiyor") + ") ekranın tamamına filtre "
              "uygulamanın bir yolu yok: Wayland bunu sadece derleyicinin kendisine izin veriyor.\n\n"
              "Desteklenenler: GNOME (Wayland), Hyprland ve X11 oturumu olan her masaüstü (KDE, XFCE, Cinnamon, MATE...).\n"
              "Giriş ekranında oturum türünü \"X11\" / \"Xorg\" seçerek kullanabilirsin.";
        return nullptr;
    }
    if (getenv("DISPLAY")) return CreateX11Backend();
    err = "Grafik oturum bulunamadı.";
    return nullptr;
}

static void Quit() {
    SaveNow();
    if (g_backend) {
        if (!g_backend->HasOwnUI()) SetFilterEnabled(false);   // uygulama kapanınca filtre de kapanır (GNOME'da panel yönetir)
        g_backend->Shutdown();
        g_backend.reset();
    }
    TrayDestroy();
    g_application_quit(G_APPLICATION(g_app));
}

static void OnActivate(GtkApplication* app, gpointer) {
    Log("activate (ilk=%d)", g_started ? 0 : 1);
    if (g_started) { ShowSettingsWindow(app, g_backend.get()); return; }
    g_started = true;

    std::string err;
    Backend* b = ChooseBackend(err);
    if (!b) { ShowError("CRT bu masaüstünde çalışamıyor", err); return; }
    g_backend.reset(b);
    Log("arka uç: %s", b->Name());
    if (!b->Start(err)) {
        ShowError("CRT başlatılamadı", err);
        g_backend.reset();
        return;
    }

    if (b->HasOwnUI()) {
        // GNOME: aç/kapat panel menüsünden ve kısayoldan; bu uygulama sadece ayarlar penceresi
        if (!g_settingsOnly) SetFilterEnabled(true);
        ShowSettingsWindow(app, b);
        return;   // pencere kapanınca uygulama biter
    }

    g_application_hold(G_APPLICATION(app));   // tepsi simgesiyle arka planda çalış
    TrayCreate(app, Quit, [app] { ShowSettingsWindow(app, g_backend.get()); });
    if (g_settingsOnly) ShowSettingsWindow(app, b);
    SetFilterEnabled(true);
}

static gboolean OnSignal(gpointer) { Quit(); return G_SOURCE_REMOVE; }

// Komut satırından ayar değiştirme: dosyayı düzenleyip çık (çalışan kopya dosyayı izliyor)
static int EditSettings(int argc, char** argv) {
    bool en = false;
    CRTParams p = ParseParams(ReadSettingsFile(), &en);
    std::string a = argv[1];
    if (a == "--toggle") en = !en;
    else if (a == "--on") en = true;
    else if (a == "--off") en = false;
    else if (a == "--preset") {
        int i = argc > 2 ? atoi(argv[2]) : -1;
        if (i < 0 || i >= (int)Preset::Count) { fprintf(stderr, "Hazır ayar 0-%d arası olmalı\n", (int)Preset::Count - 1); return 1; }
        CRTParams q = PresetParams((Preset)i);
        q.renderScale = p.renderScale; q.fps30 = p.fps30;   // kalite ve FPS hazır ayardan değil kullanıcıdan gelir
        p = q;
        en = true;
    }
    WriteSettingsFile(SerializeParams(p, en));
    // Hyprland'de uygulama çöktüyse shader ekranda kalmış olabilir: --off onu da temizlesin
    if (!en && getenv("HYPRLAND_INSTANCE_SIGNATURE"))
        g_spawn_command_line_sync("hyprctl keyword decoration:screen_shader [[EMPTY]]", nullptr, nullptr, nullptr, nullptr);
    return 0;
}

int main(int argc, char** argv) {
    XInitThreads();   // X11 arka ucu kendi thread'inde ayrı bir X bağlantısı kullanıyor

    if (argc > 1) {
        std::string a = argv[1];
        if (a == "--toggle" || a == "--on" || a == "--off" || a == "--preset") return EditSettings(argc, argv);
        if (a == "--settings") g_settingsOnly = true;
        else if (a == "--help" || a == "-h") {
            printf("Kullanım: crt [--settings | --toggle | --on | --off | --preset N]\n");
            return 0;
        }
    }

    bool en = false;
    g_params = ParseParams(ReadSettingsFile(), &en);
    g_lastWritten = ReadSettingsFile();

    g_app = gtk_application_new("local.crtfilter.app", (GApplicationFlags)0);
    g_signal_connect(g_app, "activate", G_CALLBACK(OnActivate), nullptr);
    if (!g_application_register(G_APPLICATION(g_app), nullptr, nullptr)) return 1;
    if (g_application_get_is_remote(G_APPLICATION(g_app))) {
        // Zaten çalışıyor: ondan ayarlar penceresini açmasını iste
        g_application_activate(G_APPLICATION(g_app));
        g_object_unref(g_app);
        return 0;
    }

    // Günlüğü ancak gerçekten ana kopya olduğumuz anlaşılınca sıfırla (ikinci kopya çalışanınkini silmesin)
    unlink(LogPath().c_str());
    Log("CRT başladı");

    GFile* dir = g_file_new_for_path(ConfigDir().c_str());
    GFileMonitor* mon = g_file_monitor_directory(dir, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    if (mon) g_signal_connect(mon, "changed", G_CALLBACK(OnSettingsFileChanged), nullptr);

    // Ctrl+C / oturum kapanışı: Hyprland ayarlarını geri al, imleci geri getir
    g_unix_signal_add(SIGINT, OnSignal, nullptr);
    g_unix_signal_add(SIGTERM, OnSignal, nullptr);
    g_unix_signal_add(SIGHUP, OnSignal, nullptr);

    int status = g_application_run(G_APPLICATION(g_app), 1, argv);   // kendi argümanlarımızı GApplication'a verme
    if (g_backend) { g_backend->Shutdown(); g_backend.reset(); }
    if (mon) g_object_unref(mon);
    g_object_unref(dir);
    g_object_unref(g_app);
    return status;
}
