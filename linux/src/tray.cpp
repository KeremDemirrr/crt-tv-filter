// Bildirim alanı simgesi
// AppIndicator (StatusNotifierItem) KDE, XFCE, Cinnamon, MATE, Ubuntu GNOME ve waybar'da çalışır.
// Kütüphane yoksa eski GtkStatusIcon'a (sadece X11) düşer.
#include "tray.h"
#include "app.h"
#include "settings_ui.h"
#include <dlfcn.h>

// AppIndicator çalışma anında yüklenir: kütüphane kurulu olmayan sistemlerde de program açılsın
// (yoksa eski GtkStatusIcon'a düşülür). Sadece kullandığımız 5 fonksiyon.
namespace ai {
typedef void* (*NewFn)(const char* id, const char* icon, int category);
typedef void (*SetStatusFn)(void* self, int status);
typedef void (*SetMenuFn)(void* self, GtkMenu* menu);
typedef void (*SetTitleFn)(void* self, const char* title);
NewFn create; SetStatusFn setStatus; SetMenuFn setMenu; SetTitleFn setTitle;
enum { CATEGORY_APPLICATION_STATUS = 0, STATUS_PASSIVE = 0, STATUS_ACTIVE = 1 };
bool Load() {
    for (const char* lib : { "libayatana-appindicator3.so.1", "libappindicator3.so.1" }) {
        void* h = dlopen(lib, RTLD_NOW | RTLD_GLOBAL);
        if (!h) continue;
        create = (NewFn)dlsym(h, "app_indicator_new");
        setStatus = (SetStatusFn)dlsym(h, "app_indicator_set_status");
        setMenu = (SetMenuFn)dlsym(h, "app_indicator_set_menu");
        setTitle = (SetTitleFn)dlsym(h, "app_indicator_set_title");
        if (create && setStatus && setMenu) { Log("tepsi kütüphanesi: %s", lib); return true; }
    }
    return false;
}
}

static GtkWidget* g_menu = nullptr;
static GtkWidget* g_toggleItem = nullptr;
static bool g_syncing = false;
static void (*g_quit)() = nullptr;
static std::function<void()> g_showSettings;
static void* g_indicator = nullptr;
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static GtkStatusIcon* g_statusIcon = nullptr;
G_GNUC_END_IGNORE_DEPRECATIONS

static const char* IconName() {
    GtkIconTheme* t = gtk_icon_theme_get_default();
    return gtk_icon_theme_has_icon(t, "crt-filter") ? "crt-filter" : "video-display";
}

static void BuildMenu() {
    g_menu = gtk_menu_new();
    g_toggleItem = gtk_check_menu_item_new_with_label("CRT Filtresi   (Ctrl+Alt+Shift+C)");
    g_signal_connect(g_toggleItem, "toggled", G_CALLBACK(+[](GtkCheckMenuItem* i, gpointer) {
        if (g_syncing) return;
        SetFilterEnabled(gtk_check_menu_item_get_active(i));
    }), nullptr);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), g_toggleItem);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), gtk_separator_menu_item_new());

    GtkWidget* presetsItem = gtk_menu_item_new_with_label("Hazır Ayarlar");
    GtkWidget* presets = gtk_menu_new();
    for (int i = 0; i < (int)Preset::Count; i++) {
        GtkWidget* it = gtk_menu_item_new_with_label(PresetName((Preset)i));
        g_signal_connect(it, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer d) {
            CRTParams cur = GetParams();
            CRTParams p = PresetParams((Preset)GPOINTER_TO_INT(d));
            p.renderScale = cur.renderScale;   // kalite ve FPS hazır ayardan değil kullanıcıdan gelir
            p.fps30 = cur.fps30;
            SetParams(p);
            RefreshSettingsWindow();
            if (!FilterEnabled()) SetFilterEnabled(true);
        }), GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(presets), it);
    }
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(presetsItem), presets);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), presetsItem);

    GtkWidget* settings = gtk_menu_item_new_with_label("Ayarlar…");
    g_signal_connect(settings, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer) { if (g_showSettings) g_showSettings(); }), nullptr);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), settings);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), gtk_separator_menu_item_new());
    GtkWidget* quit = gtk_menu_item_new_with_label("Çıkış");
    g_signal_connect(quit, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer) { if (g_quit) g_quit(); }), nullptr);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_menu), quit);
    gtk_widget_show_all(g_menu);
}

void TrayCreate(GtkApplication*, void (*quit)(), std::function<void()> showSettings) {
    g_quit = quit;
    g_showSettings = std::move(showSettings);
    BuildMenu();
    if (ai::Load()) {
        g_indicator = ai::create("crt-filter", IconName(), ai::CATEGORY_APPLICATION_STATUS);
        if (ai::setTitle) ai::setTitle(g_indicator, "CRT");
        ai::setStatus(g_indicator, ai::STATUS_ACTIVE);
        ai::setMenu(g_indicator, GTK_MENU(g_menu));
        Log("tepsi: AppIndicator");
    } else {
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        g_statusIcon = gtk_status_icon_new_from_icon_name(IconName());
        gtk_status_icon_set_tooltip_text(g_statusIcon, "CRT filtresi");
        auto popup = +[](GtkStatusIcon* icon, guint button, guint time, gpointer) {
            gtk_menu_popup(GTK_MENU(g_menu), nullptr, nullptr, gtk_status_icon_position_menu, icon, button, time);
        };
        g_signal_connect(g_statusIcon, "popup-menu", G_CALLBACK(popup), nullptr);
        g_signal_connect(g_statusIcon, "activate", G_CALLBACK(+[](GtkStatusIcon* icon, gpointer) {
            gtk_menu_popup(GTK_MENU(g_menu), nullptr, nullptr, gtk_status_icon_position_menu, icon, 1, gtk_get_current_event_time());
        }), nullptr);
        G_GNUC_END_IGNORE_DEPRECATIONS
        Log("tepsi: GtkStatusIcon (AppIndicator kütüphanesi yok)");
    }
    TrayUpdate();
}

void TrayUpdate() {
    if (!g_toggleItem) return;
    g_syncing = true;
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(g_toggleItem), FilterEnabled());
    g_syncing = false;
}

void TrayDestroy() {
    if (g_indicator) { ai::setStatus(g_indicator, ai::STATUS_PASSIVE); g_object_unref(g_indicator); g_indicator = nullptr; }
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    if (g_statusIcon) { g_object_unref(g_statusIcon); g_statusIcon = nullptr; }
    G_GNUC_END_IGNORE_DEPRECATIONS
    if (g_menu) { gtk_widget_destroy(g_menu); g_menu = nullptr; g_toggleItem = nullptr; }
}
