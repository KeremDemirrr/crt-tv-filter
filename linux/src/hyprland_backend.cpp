// Hyprland arka ucu
//
// Hyprland ekranın tamamına shader uygulamayı kendisi destekliyor (decoration:screen_shader).
// Ayarlar shader'a sabit olarak gömülür; değişince dosyayı yeniden yazıp tekrar yüklüyoruz.
// İmleç: donanım imleci kapatılırsa (cursor:no_hardware_cursors) imleç de görüntünün parçası olarak
// çizilip shader'dan geçer, yani bükülmüş içerikle birlikte doğru yerde tek imleç görünür.
// Titreme gibi animasyonlar için hasar takibi kapatılır (yoksa ekran değişmedikçe yeniden çizilmez).
// "hyprctl reload" bu ayarları sıfırlar; olay soketinden bunu yakalayıp yeniden uyguluyoruz.
#include "backend.h"
#include "app.h"
#include "shader_core.h"
#include <glib.h>
#include <thread>
#include <vector>
#include <algorithm>
#include <unistd.h>
#include <atomic>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>

namespace {

std::string Hyprctl(std::vector<std::string> args, bool* ok = nullptr) {
    std::vector<char*> argv;
    args.insert(args.begin(), "hyprctl");
    for (auto& a : args) argv.push_back((char*)a.c_str());
    argv.push_back(nullptr);
    gchar* out = nullptr; gint status = 0; GError* err = nullptr;
    bool r = g_spawn_sync(nullptr, argv.data(), nullptr, (GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL),
                          nullptr, nullptr, &out, nullptr, &status, &err);
    std::string s = out ? out : "";
    g_free(out);
    if (err) { Log("hyprctl çalıştırılamadı: %s", err->message); g_error_free(err); }
    if (ok) *ok = r && status == 0 && s.find("ok") != std::string::npos;
    return s;
}

// hyprctl getoption <x> -j  →  {"option": "...", "int": 2, ...}
int GetIntOption(const char* name, int def) {
    std::string j = Hyprctl({ "getoption", name, "-j" });
    size_t p = j.find("\"int\"");
    if (p == std::string::npos) return def;
    p = j.find(':', p);
    return p == std::string::npos ? def : atoi(j.c_str() + p + 1);
}

double MaxMonitorScale() {
    std::string j = Hyprctl({ "monitors", "-j" });
    double best = 1.0;
    for (size_t p = 0; (p = j.find("\"scale\"", p)) != std::string::npos; p++) {
        size_t c = j.find(':', p);
        if (c != std::string::npos) best = std::max(best, atof(j.c_str() + c + 1));
    }
    return best;
}

std::string CacheDir() {
    std::string d = std::string(g_get_user_cache_dir()) + "/crt";
    g_mkdir_with_parents(d.c_str(), 0755);
    return d;
}

class HyprlandBackend : public Backend {
public:
    const char* Name() const override { return "Hyprland"; }

    bool Start(std::string& err) override {
        bool ok = false;
        Hyprctl({ "version" }, &ok);
        std::string v = Hyprctl({ "version" });
        if (v.empty()) { err = "hyprctl bulunamadı veya Hyprland'e bağlanılamadı."; return false; }
        AddBind();
        StartEventThread();
        return true;
    }

    bool SetEnabled(bool on) override {
        if (on == enabled_) return true;
        if (on) {
            if (!savedOriginals_) {
                origHwCursor_ = GetIntOption("cursor:no_hardware_cursors", 2);
                origDamage_ = GetIntOption("debug:damage_tracking", 2);
                savedOriginals_ = true;
            }
            enabled_ = true;
            if (!Apply()) { Disable(); enabled_ = false; return false; }
        } else {
            Disable();
            enabled_ = false;
        }
        return true;
    }

    void ParamsChanged() override {
        if (!enabled_) return;
        // Kaydırıcı sürüklenirken her adımda derleme yapmayalım
        if (timer_) g_source_remove(timer_);
        timer_ = g_timeout_add(120, [](gpointer self) -> gboolean {
            auto* b = (HyprlandBackend*)self;
            b->timer_ = 0;
            if (b->enabled_) b->Apply();
            return G_SOURCE_REMOVE;
        }, this);
    }

    void Shutdown() override {
        if (timer_) { g_source_remove(timer_); timer_ = 0; }
        SetEnabled(false);
        Hyprctl({ "keyword", "unbind", "CTRL ALT SHIFT, C" });
        quit_ = true;
        if (sock_ >= 0) shutdown(sock_, SHUT_RDWR);
        if (thread_.joinable()) thread_.join();
    }

private:
    void AddBind() {
        Hyprctl({ "keyword", "bind", "CTRL ALT SHIFT, C, exec, " + ExecutablePath() + " --toggle" });
    }

    std::string BuildShader(const CRTParams& p, double scale) {
        float tint[3]; TintRGB(p.tint, tint);
        char buf[2048];
        snprintf(buf, sizeof buf,
            "#version 300 es\n"
            "precision highp float;\n"
            "in vec2 v_texcoord;\n"
            "uniform sampler2D tex;\n"
            "uniform float time;\n"
            "out vec4 fragColor;\n"
            "const float scale = %f;\n"
            "const float curvature = %f; const float scanline = %f; const float mask = %f;\n"
            "const float pixelSize = %f; const float flicker = %f; const float flickerSpeed = %f;\n"
            "const float vignette = %f; const float chroma = %f; const float bloom = %f;\n"
            "const float noise = %f; const float brightness = %f; const float saturation = %f;\n"
            "const float rollBand = %f; const float cornerRadius = %f; const float mono = %f;\n"
            "const float tintR = %f; const float tintG = %f; const float tintB = %f;\n"
            "const float jitter = %f; const float warp = %f;\n"
            // Hyprland'de v_texcoord'un y'si alttan başlar; çekirdek sol üst orijin bekler
            "#define CRT_SAMPLE(uv) texture(tex, vec2((uv).x, 1.0 - (uv).y)).rgb\n",
            scale, p.curvature, p.scanline, p.mask, p.pixelSize * scale, p.flicker, p.flickerSpeed,
            p.vignette, p.chroma, p.bloom, p.noise, p.brightness, p.saturation,
            p.rollBand, p.cornerRadius, p.mono, tint[0], tint[1], tint[2], p.jitter, p.warp ? 1.0 : 0.0);
        std::string s = buf;
        s += kCRTCoreSource;
        s += "\nvoid main() {\n"
             "    vec2 res = vec2(textureSize(tex, 0));\n"
             "    vec2 uv = vec2(v_texcoord.x, 1.0 - v_texcoord.y);\n"
             "    fragColor = crt_main(uv * res, res, time);\n"
             "}\n";
        return s;
    }

    bool Apply() {
        CRTParams p = GetParams();
        // Aynı yolu tekrar vermek shader'ı yeniden yüklemeyebilir: iki dosya arasında gidip gel
        flip_ = !flip_;
        std::string path = CacheDir() + (flip_ ? "/hypr_crt_a.frag" : "/hypr_crt_b.frag");
        std::string src = BuildShader(p, MaxMonitorScale());
        if (!g_file_set_contents(path.c_str(), src.c_str(), (gssize)src.size(), nullptr)) {
            ShowError("CRT", "Shader dosyası yazılamadı: " + path);
            return false;
        }
        bool ok = false;
        std::string out = Hyprctl({ "keyword", "decoration:screen_shader", path }, &ok);
        if (!ok) {
            Log("Hyprland shader yüklenemedi: %s", out.c_str());
            ShowError("CRT", "Hyprland shader'ı yükleyemedi:\n" + out);
            return false;
        }
        bool animated = p.flicker > 0.001 || p.noise > 0.001 || p.rollBand > 0.001 || p.jitter > 0.001;
        Hyprctl({ "keyword", "cursor:no_hardware_cursors", p.warp ? "1" : std::to_string(origHwCursor_) });
        Hyprctl({ "keyword", "debug:damage_tracking", animated ? "0" : std::to_string(origDamage_) });
        Log("Hyprland: shader uygulandı (%s)", path.c_str());
        return true;
    }

    void Disable() {
        Hyprctl({ "keyword", "decoration:screen_shader", "[[EMPTY]]" });
        if (savedOriginals_) {
            Hyprctl({ "keyword", "cursor:no_hardware_cursors", std::to_string(origHwCursor_) });
            Hyprctl({ "keyword", "debug:damage_tracking", std::to_string(origDamage_) });
        }
    }

    // Hyprland olayları: yapılandırma yeniden yüklenince bizim "keyword" ayarlarımız silinir
    void StartEventThread() {
        const char* sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
        if (!sig) return;
        std::vector<std::string> paths;
        if (const char* rt = getenv("XDG_RUNTIME_DIR")) paths.push_back(std::string(rt) + "/hypr/" + sig + "/.socket2.sock");
        paths.push_back(std::string("/tmp/hypr/") + sig + "/.socket2.sock");
        for (auto& path : paths) {
            int fd = socket(AF_UNIX, SOCK_STREAM, 0);
            sockaddr_un addr = {};
            addr.sun_family = AF_UNIX;
            strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
            if (connect(fd, (sockaddr*)&addr, sizeof addr) == 0) { sock_ = fd; break; }
            close(fd);
        }
        if (sock_ < 0) { Log("Hyprland olay soketine bağlanılamadı"); return; }
        thread_ = std::thread([this] {
            std::string buf;
            char chunk[4096];
            while (!quit_) {
                ssize_t n = read(sock_, chunk, sizeof chunk);
                if (n <= 0) break;
                buf.append(chunk, n);
                size_t nl;
                while ((nl = buf.find('\n')) != std::string::npos) {
                    std::string line = buf.substr(0, nl);
                    buf.erase(0, nl + 1);
                    if (line.rfind("configreloaded>>", 0) == 0) {
                        PostToMain([this] {
                            Log("Hyprland yapılandırması yeniden yüklendi, filtre tekrar uygulanıyor");
                            AddBind();
                            if (enabled_) Apply();
                        });
                    }
                }
            }
            close(sock_);
            sock_ = -1;
        });
    }

    bool enabled_ = false, savedOriginals_ = false, flip_ = false;
    int origHwCursor_ = 2, origDamage_ = 2;
    guint timer_ = 0;
    int sock_ = -1;
    std::thread thread_;
    std::atomic<bool> quit_{false};
};

// --- GNOME (Wayland) ---------------------------------------------------------------------------
// Çizimi GNOME Shell eklentisi yapar; uygulama sadece ayar dosyasını yazar. Burada yalnızca
// eklentinin kurulu ve etkin olduğunu doğruluyoruz.
const char* kGnomeUuid = "crt@local.crtfilter";

class GnomeBackend : public Backend {
public:
    const char* Name() const override { return "GNOME"; }
    bool SupportsFps30() const override { return true; }
    bool HasOwnUI() const override { return true; }

    bool Start(std::string& err) override {
        std::string userDir = std::string(g_get_user_data_dir()) + "/gnome-shell/extensions/" + kGnomeUuid;
        bool installed = g_file_test(userDir.c_str(), G_FILE_TEST_IS_DIR) ||
                         g_file_test((std::string("/usr/share/gnome-shell/extensions/") + kGnomeUuid).c_str(), G_FILE_TEST_IS_DIR);
        if (!installed) {
            err = "GNOME'da (Wayland) filtreyi GNOME Shell eklentisi uygular ve eklenti kurulu değil.\n\n"
                  "Kurmak için uygulama klasöründe ./install.sh çalıştır, sonra oturumu kapatıp tekrar aç.";
            return false;
        }
        std::string info = Info();
        if (IsActive(info)) return true;
        // Kurulu ama kapalı: aç (GNOME eklentiyi zaten tanıyorsa hemen yüklenir)
        const char* en[] = { "gnome-extensions", "enable", kGnomeUuid, nullptr };
        g_spawn_sync(nullptr, (char**)en, nullptr, (GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL | G_SPAWN_STDOUT_TO_DEV_NULL),
                     nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        g_usleep(400 * 1000);
        if (IsActive(Info())) { Log("GNOME eklentisi etkinleştirildi"); return true; }
        // Wayland'de yeni kurulan eklenti ancak oturum yeniden açılınca yüklenir
        err = "GNOME eklentisi kurulu ama GNOME Shell onu henüz yüklemedi.\n"
              "Oturumu kapatıp tekrar açman gerekiyor (Wayland'de GNOME Shell yeniden başlatılamıyor).";
        return false;
    }
    static std::string Info() {
        gchar* out = nullptr;
        const char* argv[] = { "gnome-extensions", "info", kGnomeUuid, nullptr };
        g_spawn_sync(nullptr, (char**)argv, nullptr, (GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL),
                     nullptr, nullptr, &out, nullptr, nullptr, nullptr);
        std::string s = out ? out : "";
        g_free(out);
        return s;
    }
    // GNOME 45: "State: ENABLED", 46+: "State: ACTIVE"
    static bool IsActive(const std::string& info) {
        return info.find("State: ACTIVE") != std::string::npos || info.find("State: ENABLED") != std::string::npos;
    }
    bool SetEnabled(bool) override { return true; }   // ayar dosyasındaki enabled=1/0'ı eklenti izliyor
    void Shutdown() override {}
};

} // namespace

Backend* CreateHyprlandBackend() { return new HyprlandBackend(); }
Backend* CreateGnomeBackend() { return new GnomeBackend(); }
