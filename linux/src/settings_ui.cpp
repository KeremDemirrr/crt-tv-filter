// Ayarlar penceresi - macOS SettingsView ve Windows settings_ui ile aynı bölümler, kaydırıcılar ve ↺ düğmeleri
#include "settings_ui.h"
#include "app.h"
#include "backend.h"
#include <cmath>
#include <vector>

namespace {

struct Row {
    const char* title;
    double CRTParams::* field;   // nullptr = bölüm başlığı
    double min, max, step;
    int digits;
};

const Row kRows[] = {
    { "Tüp", nullptr, 0, 0, 0, 0 },
    { "Kavis",               &CRTParams::curvature,    0, 1,    0.01, 2 },
    { "Köşe yuvarlaklığı",   &CRTParams::cornerRadius, 0, 1,    0.01, 2 },
    { "Vinyet",              &CRTParams::vignette,     0, 1.5,  0.01, 2 },
    { "Görüntü", nullptr, 0, 0, 0, 0 },
    { "Piksel boyutu",       &CRTParams::pixelSize,    1, 8,    0.5,  1 },
    { "Tarama çizgisi",      &CRTParams::scanline,     0, 1,    0.01, 2 },
    { "Gölge maskesi (RGB)", &CRTParams::mask,         0, 1,    0.01, 2 },
    { "Renk sapması",        &CRTParams::chroma,       0, 1,    0.01, 2 },
    { "Parlama (bloom)",     &CRTParams::bloom,        0, 1,    0.01, 2 },
    { "Parlaklık",           &CRTParams::brightness,   0.5, 1.8, 0.01, 2 },
    { "Doygunluk",           &CRTParams::saturation,   0, 2,    0.01, 2 },
    { "Analog kusurlar", nullptr, 0, 0, 0, 0 },
    { "Titreme (flicker)",   &CRTParams::flicker,      0, 1,    0.01, 2 },
    { "Titreme hızı (Hz)",   &CRTParams::flickerSpeed, 1, 30,   1,    0 },
    { "Parazit",             &CRTParams::noise,        0, 1,    0.01, 2 },
    { "Yuvarlanan bant",     &CRTParams::rollBand,     0, 1,    0.01, 2 },
    { "Sinyal kayması",      &CRTParams::jitter,       0, 1,    0.01, 2 },
    { "Monokrom", nullptr, 0, 0, 0, 0 },
    { "Fosfor miktarı",      &CRTParams::mono,         0, 1,    0.01, 2 },
};
const int kRowCount = sizeof(kRows) / sizeof(kRows[0]);

struct RowWidgets { GtkWidget* scale = nullptr; GtkWidget* value = nullptr; GtkWidget* reset = nullptr; };

GtkWidget* g_win = nullptr;
RowWidgets g_rows[kRowCount];
GtkWidget *g_presets, *g_qFast, *g_qFull, *g_fps30, *g_fps30Reset, *g_warp, *g_warpReset, *g_tint, *g_tintReset;
bool g_syncing = false;

void SetValueLabel(int i, double v) {
    char buf[32];
    snprintf(buf, sizeof buf, "%.*f", kRows[i].digits, v);
    gtk_label_set_text(GTK_LABEL(g_rows[i].value), buf);
}

void Sync() {
    if (!g_win) return;
    g_syncing = true;
    CRTParams p = GetParams();
    const CRTParams& b = BaseParams();
    for (int i = 0; i < kRowCount; i++) {
        if (!kRows[i].field) continue;
        double v = p.*(kRows[i].field);
        gtk_range_set_value(GTK_RANGE(g_rows[i].scale), v);
        SetValueLabel(i, v);
        gtk_widget_set_sensitive(g_rows[i].reset, std::fabs(v - b.*(kRows[i].field)) > 0.0001);
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.renderScale >= 2 ? g_qFull : g_qFast), TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_fps30), p.fps30);
    gtk_widget_set_sensitive(g_fps30Reset, p.fps30 != b.fps30);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_warp), p.warp);
    gtk_widget_set_sensitive(g_warpReset, p.warp != b.warp);
    gtk_combo_box_set_active(GTK_COMBO_BOX(g_tint), p.tint);
    gtk_widget_set_sensitive(g_tintReset, p.tint != b.tint);
    g_syncing = false;
}

template <typename F> void Change(F fn) {
    if (g_syncing) return;
    CRTParams p = GetParams();
    fn(p);
    SetParams(p);
    Sync();
}

GtkWidget* ResetButton() {
    GtkWidget* b = gtk_button_new_with_label("↺");
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(b, "Standart TV değerine döndür");
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    return b;
}

GtkWidget* Label(const char* text, bool bold = false) {
    GtkWidget* l = gtk_label_new(nullptr);
    if (bold) {
        gchar* m = g_markup_printf_escaped("<b>%s</b>", text);
        gtk_label_set_markup(GTK_LABEL(l), m);
        g_free(m);
    } else {
        gtk_label_set_text(GTK_LABEL(l), text);
    }
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    return l;
}

void Build(GtkApplication* app, const Backend* be) {
    g_win = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(g_win), "CRT Ayarları");
    gtk_window_set_default_size(GTK_WINDOW(g_win), 540, 780);
    gtk_window_set_icon_name(GTK_WINDOW(g_win), "video-display");
    g_signal_connect(g_win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) { g_win = nullptr; }), nullptr);

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(g_win), scroll);

    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    g_object_set(grid, "margin", 16, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    int r = 0;

    // Hazır ayar + Tümünü sıfırla
    gtk_grid_attach(GTK_GRID(grid), Label("Hazır ayar"), 0, r, 1, 1);
    g_presets = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(g_presets), "Seç…");
    for (int i = 0; i < (int)Preset::Count; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(g_presets), PresetName((Preset)i));
    gtk_combo_box_set_active(GTK_COMBO_BOX(g_presets), 0);
    g_signal_connect(g_presets, "changed", G_CALLBACK(+[](GtkComboBox* c, gpointer) {
        int sel = gtk_combo_box_get_active(c);
        if (g_syncing || sel <= 0) return;
        Change([sel](CRTParams& p) {
            CRTParams q = PresetParams((Preset)(sel - 1));
            q.renderScale = p.renderScale; q.fps30 = p.fps30;
            p = q;
        });
        g_syncing = true; gtk_combo_box_set_active(c, 0); g_syncing = false;
    }), nullptr);
    GtkWidget* resetAll = gtk_button_new_with_label("Tümünü sıfırla");
    g_signal_connect(resetAll, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) {
        Change([](CRTParams& p) { CRTParams q = BaseParams(); q.renderScale = p.renderScale; q.fps30 = p.fps30; p = q; });
    }), nullptr);
    GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(top), g_presets, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(top), resetAll, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), top, 1, r++, 3, 1);

    // Kalite
    gtk_grid_attach(GTK_GRID(grid), Label("Kalite"), 0, r, 1, 1);
    g_qFast = gtk_radio_button_new_with_label(nullptr, "Hızlı (1x)");
    g_qFull = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(g_qFast), "Tam çözünürlük (2x)");
    auto onQuality = +[](GtkToggleButton* b, gpointer full) {
        if (!gtk_toggle_button_get_active(b)) return;
        bool f = GPOINTER_TO_INT(full);
        Change([f](CRTParams& p) { p.renderScale = f ? 2.0 : 1.0; });
    };
    g_signal_connect(g_qFast, "toggled", G_CALLBACK(onQuality), GINT_TO_POINTER(0));
    g_signal_connect(g_qFull, "toggled", G_CALLBACK(onQuality), GINT_TO_POINTER(1));
    GtkWidget* q = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(q), g_qFast, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(q), g_qFull, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), q, 1, r++, 3, 1);
    if (!be || !be->SupportsQuality()) {
        gtk_widget_set_sensitive(q, FALSE);
        gtk_widget_set_tooltip_text(q, "Bu masaüstünde filtre her zaman ekranın kendi çözünürlüğünde çizilir");
    }

    // 30 FPS
    g_fps30 = gtk_check_button_new_with_label("30 FPS modu (daha az güç ve ısı, hareket daha az akıcı)");
    g_signal_connect(g_fps30, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer) {
        bool on = gtk_toggle_button_get_active(b);
        Change([on](CRTParams& p) { p.fps30 = on; });
    }), nullptr);
    g_fps30Reset = ResetButton();
    g_signal_connect(g_fps30Reset, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { Change([](CRTParams& p) { p.fps30 = BaseParams().fps30; }); }), nullptr);
    gtk_grid_attach(GTK_GRID(grid), g_fps30, 0, r, 3, 1);
    gtk_grid_attach(GTK_GRID(grid), g_fps30Reset, 3, r++, 1, 1);
    if (!be || !be->SupportsFps30()) {
        gtk_widget_set_sensitive(g_fps30, FALSE);
        gtk_widget_set_tooltip_text(g_fps30, "Hyprland'de kare hızını derleyici belirler");
    }

    for (int i = 0; i < kRowCount; i++) {
        const Row& row = kRows[i];
        if (!row.field) {
            GtkWidget* h = Label(row.title, true);
            gtk_widget_set_margin_top(h, 12);
            gtk_grid_attach(GTK_GRID(grid), h, 0, r++, 4, 1);
            if (i == 0) {   // "Tüp" bölümünün başına bükme anahtarı
                g_warp = gtk_check_button_new_with_label("Görüntüyü bük (imleç de bükülerek çizilir)");
                g_signal_connect(g_warp, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer) {
                    bool on = gtk_toggle_button_get_active(b);
                    Change([on](CRTParams& p) { p.warp = on; });
                }), nullptr);
                g_warpReset = ResetButton();
                g_signal_connect(g_warpReset, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { Change([](CRTParams& p) { p.warp = BaseParams().warp; }); }), nullptr);
                gtk_grid_attach(GTK_GRID(grid), g_warp, 0, r, 3, 1);
                gtk_grid_attach(GTK_GRID(grid), g_warpReset, 3, r++, 1, 1);
            }
            continue;
        }
        gtk_grid_attach(GTK_GRID(grid), Label(row.title), 0, r, 1, 1);
        GtkWidget* sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, row.min, row.max, row.step);
        gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
        gtk_widget_set_hexpand(sc, TRUE);
        gtk_widget_set_size_request(sc, 220, -1);
        g_signal_connect(sc, "value-changed", G_CALLBACK(+[](GtkRange* range, gpointer d) {
            if (g_syncing) return;
            int i = GPOINTER_TO_INT(d);
            double v = gtk_range_get_value(range);
            if (kRows[i].step >= 0.5) v = std::round(v / kRows[i].step) * kRows[i].step;
            CRTParams p = GetParams();
            p.*(kRows[i].field) = v;
            SetParams(p);
            // Sürüklerken kaydırıcıyı yeniden konumlandırmadan sadece değeri güncelle
            SetValueLabel(i, v);
            gtk_widget_set_sensitive(g_rows[i].reset, std::fabs(v - BaseParams().*(kRows[i].field)) > 0.0001);
        }), GINT_TO_POINTER(i));
        GtkWidget* val = gtk_label_new("");
        gtk_label_set_width_chars(GTK_LABEL(val), 5);
        gtk_label_set_xalign(GTK_LABEL(val), 1);
        GtkWidget* rb = ResetButton();
        g_signal_connect(rb, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
            int i = GPOINTER_TO_INT(d);
            Change([i](CRTParams& p) { p.*(kRows[i].field) = BaseParams().*(kRows[i].field); });
        }), GINT_TO_POINTER(i));
        gtk_grid_attach(GTK_GRID(grid), sc, 1, r, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), val, 2, r, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), rb, 3, r++, 1, 1);
        g_rows[i] = { sc, val, rb };
    }

    // Monokrom rengi
    gtk_grid_attach(GTK_GRID(grid), Label("Renk"), 0, r, 1, 1);
    g_tint = gtk_combo_box_text_new();
    for (const char* t : { "Yeşil", "Kehribar", "Beyaz" }) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(g_tint), t);
    g_signal_connect(g_tint, "changed", G_CALLBACK(+[](GtkComboBox* c, gpointer) {
        int t = gtk_combo_box_get_active(c);
        if (t >= 0) Change([t](CRTParams& p) { p.tint = t; });
    }), nullptr);
    g_tintReset = ResetButton();
    g_signal_connect(g_tintReset, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { Change([](CRTParams& p) { p.tint = BaseParams().tint; }); }), nullptr);
    gtk_grid_attach(GTK_GRID(grid), g_tint, 1, r, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), g_tintReset, 3, r++, 1, 1);

    GtkWidget* hint = Label("Aç/Kapat: Ctrl+Alt+Shift+C   ·   ↺ o ayarı Standart TV değerine döndürür");
    gtk_style_context_add_class(gtk_widget_get_style_context(hint), "dim-label");
    gtk_widget_set_margin_top(hint, 14);
    gtk_grid_attach(GTK_GRID(grid), hint, 0, r++, 4, 1);

    Sync();
    gtk_widget_show_all(g_win);
}

} // namespace

void ShowSettingsWindow(GtkApplication* app, const Backend* backend) {
    if (!g_win) Build(app, backend);
    gtk_window_present(GTK_WINDOW(g_win));
}

void RefreshSettingsWindow() { Sync(); }
