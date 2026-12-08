// X11 arka ucu
//
// Windows'taki WDA_EXCLUDEFROMCAPTURE'ın X11'de karşılığı yok: ekranın tamamını yakalarsak kendi
// çıktımızı da yakalar, filtre kendini tekrar tekrar işlerdi. Bu yüzden ekranı pencere pencere
// topluyoruz: her üst düzey pencerenin içeriğini XComposite ile bir pixmap olarak alıp
// (GLX_EXT_texture_from_pixmap ile kopyasız doku), yığın sırasıyla kendimiz birleştiriyoruz ve
// kendi kaplama penceremizi atlıyoruz. Sonra CRT shader'ı monitör monitör uygulanıyor.
//
// Kaplama: override-redirect (pencere yöneticisi dokunmaz), giriş şekli boş (tıklamalar alttaki
// pencerelere geçer), sürekli en üstte. İmleç XFixes ile gizlenir ve bükülmüş haliyle çizilir;
// XFixes gizlemesi istemciye bağlı olduğundan uygulama çökse bile imleç kendiliğinden geri gelir.
#include "backend.h"
#include "app.h"
#include "shader_core.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/Xrandr.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <GL/glext.h>
#include <GL/glxext.h>

#include <atomic>
#include <thread>
#include <vector>
#include <unordered_map>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <poll.h>

// ---------------------------------------------------------------------------------------------
// GL 2.0+ fonksiyonları çalışma anında yüklenir (libGL sürümünden bağımsız)
#define CRT_GL_FUNCS(X) \
    X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLUNIFORM1FPROC, glUniform1f) X(PFNGLUNIFORM1IPROC, glUniform1i) \
    X(PFNGLUNIFORM2FPROC, glUniform2f) X(PFNGLUNIFORM4FPROC, glUniform4f) \
    X(PFNGLDELETESHADERPROC, glDeleteShader) X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer)

#define DECL_FN(type, name) static type p_##name = nullptr;
CRT_GL_FUNCS(DECL_FN)
#undef DECL_FN
static PFNGLXBINDTEXIMAGEEXTPROC p_glXBindTexImageEXT = nullptr;
static PFNGLXRELEASETEXIMAGEEXTPROC p_glXReleaseTexImageEXT = nullptr;
static PFNGLXSWAPINTERVALEXTPROC p_glXSwapIntervalEXT = nullptr;
static PFNGLXSWAPINTERVALMESAPROC p_glXSwapIntervalMESA = nullptr;

static bool LoadGL(std::string& missing) {
#define LOAD_FN(type, name) p_##name = (type)glXGetProcAddressARB((const GLubyte*)#name); if (!p_##name) missing += #name " ";
    CRT_GL_FUNCS(LOAD_FN)
#undef LOAD_FN
    p_glXBindTexImageEXT = (PFNGLXBINDTEXIMAGEEXTPROC)glXGetProcAddressARB((const GLubyte*)"glXBindTexImageEXT");
    p_glXReleaseTexImageEXT = (PFNGLXRELEASETEXIMAGEEXTPROC)glXGetProcAddressARB((const GLubyte*)"glXReleaseTexImageEXT");
    p_glXSwapIntervalEXT = (PFNGLXSWAPINTERVALEXTPROC)glXGetProcAddressARB((const GLubyte*)"glXSwapIntervalEXT");
    p_glXSwapIntervalMESA = (PFNGLXSWAPINTERVALMESAPROC)glXGetProcAddressARB((const GLubyte*)"glXSwapIntervalMESA");
    if (!p_glXBindTexImageEXT || !p_glXReleaseTexImageEXT) missing += "glXBindTexImageEXT ";
    return missing.empty();
}

// ---------------------------------------------------------------------------------------------
// X hataları: pencereler her an yok olabilir (BadWindow, BadMatch, BadDamage...). Xlib'in varsayılan
// davranışı programı kapatmak; kendi bağlantımızdaki hataları sayıp yutuyoruz, GTK'nınkileri ona bırakıyoruz.
static Display* g_dpy = nullptr;
static std::atomic<int> g_xerrors{0};
static int (*g_prevErrorHandler)(Display*, XErrorEvent*) = nullptr;
static int CrtXErrorHandler(Display* d, XErrorEvent* e) {
    if (d == g_dpy) { g_xerrors++; return 0; }
    return g_prevErrorHandler ? g_prevErrorHandler(d, e) : 0;
}

// ---------------------------------------------------------------------------------------------
static const char* kVertexSrc = "#version 130\nvoid main() { gl_Position = gl_Vertex; }\n";

static std::string FragmentSource() {
    std::string s =
        "#version 130\n"
        "uniform sampler2D tex;\n"
        "uniform sampler2D curTex;\n"
        "uniform vec4 srcRect;\n"     // monitörün birleştirilmiş dokudaki yeri (0..1, sol üst orijin)
        "uniform vec2 vpOrigin;\n"
        "uniform vec2 uRes;\n"
        "uniform float time;\n"
        "uniform float scale, curvature, scanline, mask, pixelSize, flicker, vignette, chroma, bloom;\n"
        "uniform float noise, brightness, saturation, rollBand, cornerRadius, mono, tintR, tintG, tintB;\n"
        "uniform float jitter, flickerSpeed, warp, curOn, curX, curY, curW, curH;\n"
        "out vec4 fragColor;\n"
        "#define CRT_HAS_CURSOR 1\n"
        // FBO dokusunda v=0 alt kenar
        "#define CRT_SAMPLE(uv) texture(tex, vec2(srcRect.x + (uv).x * srcRect.z, 1.0 - (srcRect.y + (uv).y * srcRect.w))).rgb\n"
        "#define CRT_CURSOR(uv) texture(curTex, (uv))\n";
    s += kCRTCoreSource;
    s += "\nvoid main() {\n"
         "    vec2 px = gl_FragCoord.xy - vpOrigin;\n"
         "    px.y = uRes.y - px.y;\n"
         "    fragColor = crt_main(px, uRes, time);\n"
         "}\n";
    return s;
}

// ---------------------------------------------------------------------------------------------
namespace {

struct WinInfo {
    Window id = 0;
    int x = 0, y = 0, w = 0, h = 0, bw = 0, depth = 0;
    bool inputOnly = false;
    bool viewable = false;
    Damage damage = 0;
    Pixmap pix = 0;
    GLXPixmap glxpix = 0;
    GLuint tex = 0;
    bool bound = false;     // doku pixmap'e bağlı
    bool dirty = true;      // içerik değişti, yeniden bağlanmalı
    bool yInverted = false;
    bool argb = false;
    float opacity = 1.0f;   // _NET_WM_WINDOW_OPACITY
};

struct Monitor { int x, y, w, h; };

class X11Backend : public Backend {
public:
    const char* Name() const override { return "X11"; }
    bool SupportsQuality() const override { return true; }
    bool SupportsFps30() const override { return true; }

    bool Start(std::string& err) override {
        dpy_ = XOpenDisplay(nullptr);
        if (!dpy_) { err = "X sunucusuna bağlanılamadı (DISPLAY ayarlı değil mi?)"; return false; }
        g_dpy = dpy_;
        g_prevErrorHandler = XSetErrorHandler(CrtXErrorHandler);
        scr_ = DefaultScreen(dpy_);
        root_ = RootWindow(dpy_, scr_);

        int ev, er, maj = 0, min = 0;
        if (!XCompositeQueryExtension(dpy_, &ev, &er) || (XCompositeQueryVersion(dpy_, &maj, &min), maj == 0 && min < 2)) {
            err = "X sunucusunda Composite eklentisi (0.2+) yok."; return false;
        }
        if (!XDamageQueryExtension(dpy_, &damageEv_, &er)) { err = "X sunucusunda Damage eklentisi yok."; return false; }
        if (!XFixesQueryExtension(dpy_, &fixesEv_, &er)) { err = "X sunucusunda XFixes eklentisi yok."; return false; }
        int fmaj = 4, fmin = 0; XFixesQueryVersion(dpy_, &fmaj, &fmin);
        if (fmaj < 4) { err = "XFixes 4.0+ gerekli (imleci gizlemek için)."; return false; }
        if (!XShapeQueryExtension(dpy_, &ev, &er)) { err = "X sunucusunda Shape eklentisi yok."; return false; }
        hasRandr_ = XRRQueryExtension(dpy_, &randrEv_, &er);

        // Ctrl+Alt+Shift+C (NumLock/CapsLock açıkken de çalışsın)
        keycode_ = XKeysymToKeycode(dpy_, XK_c);
        unsigned mods = ControlMask | Mod1Mask | ShiftMask;
        int before = g_xerrors;
        for (unsigned extra : { 0u, (unsigned)LockMask, (unsigned)Mod2Mask, (unsigned)(LockMask | Mod2Mask) })
            XGrabKey(dpy_, keycode_, mods | extra, root_, True, GrabModeAsync, GrabModeAsync);
        XSync(dpy_, False);
        if (g_xerrors != before) Log("Ctrl+Alt+Shift+C kısayolu alınamadı (başka bir uygulama kullanıyor olabilir)");

        XSelectInput(dpy_, root_, SubstructureNotifyMask | StructureNotifyMask | PropertyChangeMask);
        XFixesSelectCursorInput(dpy_, root_, XFixesDisplayCursorNotifyMask);
        if (hasRandr_) XRRSelectInput(dpy_, root_, RRScreenChangeNotifyMask);
        XFlush(dpy_);

        thread_ = std::thread([this] { Loop(); });
        return true;
    }

    bool SetEnabled(bool on) override {
        want_ = on;
        return true;   // açılamazsa thread hatayı bildirip filtreyi kapatır
    }

    void Shutdown() override {
        quit_ = true;
        if (thread_.joinable()) thread_.join();
        if (dpy_) { XCloseDisplay(dpy_); dpy_ = nullptr; g_dpy = nullptr; }
    }

private:
    // --- Ana döngü (kendi thread'i, kendi X bağlantısı) -------------------------------------
    void Loop() {
        int fd = ConnectionNumber(dpy_);
        while (!quit_) {
            double now = NowSeconds();
            if (want_ && !active_ && now >= retryAt_) {
                std::string err;
                if (!Activate(err)) {
                    Deactivate();
                    Log("X11: başlatılamadı: %s", err.c_str());
                    want_ = false;
                    PostToMain([err] { SetFilterEnabled(false); ShowError("CRT başlatılamadı", err); });
                }
            } else if (!want_ && active_) {
                Deactivate();
            }
            if (active_ && rebuildAt_ > 0 && now >= rebuildAt_) {
                rebuildAt_ = 0;
                Log("X11: ekran yapısı değişti, yeniden kuruluyor");
                Deactivate();   // döngünün başında tekrar açılır
                continue;
            }

            while (XPending(dpy_)) { XEvent e; XNextEvent(dpy_, &e); HandleEvent(e); }

            if (!active_) { struct pollfd p = { fd, POLLIN, 0 }; poll(&p, 1, 100); continue; }

            uint64_t ver = 0;
            CRTParams prm = GetParams(&ver);
            UpdateCursorHiding(prm);

            bool animated = prm.flicker > 0.001 || prm.noise > 0.001 || prm.rollBand > 0.001 || prm.jitter > 0.001;
            QueryPointer();
            bool cursorMoved = cursorHidden_ && (ptrX_ != lastPtrX_ || ptrY_ != lastPtrY_ || cursorChanged_);
            bool need = contentDirty_ || animated || cursorMoved || ver != lastVer_ || now - lastRender_ > 1.0;
            double minGap = prm.fps30 ? 1.0 / 30 : 1.0 / 60;
            // Dikey senkron yoksa (sürücü desteklemiyorsa) kareleri kendimiz aralıklayalım
            if (need && !vsync_ && now - lastRender_ < minGap) {
                struct pollfd p = { fd, POLLIN, 0 }; poll(&p, 1, (int)((minGap - (now - lastRender_)) * 1000) + 1);
                continue;
            }
            if (!need) { struct pollfd p = { fd, POLLIN, 0 }; poll(&p, 1, prm.fps30 ? 33 : 8); continue; }

            lastVer_ = ver;
            lastPtrX_ = ptrX_; lastPtrY_ = ptrY_;
            lastRender_ = now;
            Render(prm);
            KeepOnTop();

            if (++frames_, now - fpsStart_ >= 10) {
                Log("X11: fps=%.1f pencere=%zu", frames_ / (now - fpsStart_), stack_.size());
                frames_ = 0; fpsStart_ = now;
            }
        }
        Deactivate();
        XUngrabKey(dpy_, keycode_, AnyModifier, root_);
        XSync(dpy_, False);
    }

    // --- Kurulum ----------------------------------------------------------------------------
    bool Activate(std::string& err) {
        rootW_ = DisplayWidth(dpy_, scr_);
        rootH_ = DisplayHeight(dpy_, scr_);

        const char* ext = glXQueryExtensionsString(dpy_, scr_);
        if (!ext || !strstr(ext, "GLX_EXT_texture_from_pixmap")) {
            err = "Ekran kartı sürücüsü GLX_EXT_texture_from_pixmap desteklemiyor.\n"
                  "(Mesa, NVIDIA ve AMD sürücülerinde vardır; sanal makinede 3D hızlandırmayı açmak gerekebilir.)";
            return false;
        }
        if (!FindPixmapConfigs()) { err = "Pencere görüntülerini dokuya bağlamak için uygun GLX yapılandırması bulunamadı."; return false; }

        // Bütün üst düzey pencereler pixmap'e yönlendirilsin. "Automatic": X sunucusu yine kendisi çizer,
        // çalışan bir derleyici (picom, KWin, xfwm4, Mutter) varsa onunla birlikte çalışır.
        XCompositeRedirectSubwindows(dpy_, root_, CompositeRedirectAutomatic);
        redirected_ = true;

        // Pencere için GL yapılandırması (24 bit opak görsel: derleyici kaplamayı opak bilsin)
        int attrs[] = { GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT,
                        GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_DOUBLEBUFFER, True, None };
        int n = 0;
        GLXFBConfig* cfgs = glXChooseFBConfig(dpy_, scr_, attrs, &n);
        GLXFBConfig winCfg = nullptr;
        XVisualInfo* vi = nullptr;
        for (int i = 0; i < n && !winCfg; i++) {
            XVisualInfo* v = glXGetVisualFromFBConfig(dpy_, cfgs[i]);
            if (v && v->depth == 24) { winCfg = cfgs[i]; vi = v; }
            else if (v) XFree(v);
        }
        if (cfgs) XFree(cfgs);
        if (!winCfg) { err = "Uygun OpenGL pencere yapılandırması bulunamadı."; return false; }

        XSetWindowAttributes swa = {};
        swa.override_redirect = True;
        swa.colormap = XCreateColormap(dpy_, root_, vi->visual, AllocNone);
        swa.border_pixel = 0;
        swa.background_pixmap = None;
        swa.event_mask = ExposureMask;
        ov_ = XCreateWindow(dpy_, root_, 0, 0, rootW_, rootH_, 0, vi->depth, InputOutput, vi->visual,
                            CWOverrideRedirect | CWColormap | CWBorderPixel | CWBackPixmap | CWEventMask, &swa);
        colormap_ = swa.colormap;
        XFree(vi);

        // Tıklamalar alttaki pencerelere geçsin: giriş şekli boş
        XShapeCombineRectangles(dpy_, ov_, ShapeInput, 0, 0, nullptr, 0, ShapeSet, YXBanded);
        XStoreName(dpy_, ov_, "CRT");
        XClassHint ch = { (char*)"crt-overlay", (char*)"CRT" };
        XSetClassHint(dpy_, ov_, &ch);
        // Derleyiciler: gölge ekleme, mümkünse bizi doğrudan göster (gecikme azalır)
        long zero = 0, one = 1;
        XChangeProperty(dpy_, ov_, XInternAtom(dpy_, "_COMPTON_SHADOW", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char*)&zero, 1);
        XChangeProperty(dpy_, ov_, XInternAtom(dpy_, "_NET_WM_BYPASS_COMPOSITOR", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char*)&one, 1);

        ctx_ = glXCreateNewContext(dpy_, winCfg, GLX_RGBA_TYPE, nullptr, True);
        if (!ctx_) { err = "OpenGL bağlamı oluşturulamadı."; return false; }
        XMapRaised(dpy_, ov_);
        XSync(dpy_, False);
        if (!glXMakeCurrent(dpy_, ov_, ctx_)) { err = "OpenGL bağlamı etkinleştirilemedi."; return false; }

        std::string missing;
        if (!LoadGL(missing)) { err = "OpenGL 3.0 gerekli. Eksik: " + missing; return false; }
        Log("X11: GL %s / %s", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));

        vsync_ = false;
        if (p_glXSwapIntervalEXT) { p_glXSwapIntervalEXT(dpy_, ov_, 1); vsync_ = true; }
        else if (p_glXSwapIntervalMESA) vsync_ = p_glXSwapIntervalMESA(1) == 0;
        swapInterval_ = 1;

        if (!BuildProgram(err)) return false;
        if (!CreateCompositeTarget(err)) return false;

        // İmleç dokusu (boş başlar)
        glGenTextures(1, &curTex_);
        glBindTexture(GL_TEXTURE_2D, curTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        uint32_t clear = 0;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_BGRA, GL_UNSIGNED_BYTE, &clear);
        cursorChanged_ = true;

        QueryMonitors();
        LoadDpi();
        UpdateBackground();

        // Mevcut pencereler
        stackDirty_ = true;
        RefreshStack();
        for (auto& kv : wins_) BindPixmap(kv.second);

        active_ = true;
        contentDirty_ = true;
        lastRender_ = 0;
        fpsStart_ = NowSeconds(); frames_ = 0;
        Log("X11: açıldı %dx%d, %zu monitör, vsync=%d", rootW_, rootH_, monitors_.size(), vsync_ ? 1 : 0);
        return true;
    }

    void Deactivate() {
        if (cursorHidden_) { XFixesShowCursor(dpy_, root_); cursorHidden_ = false; }
        if (ctx_) {
            glXMakeCurrent(dpy_, ov_, ctx_);
            for (auto& kv : wins_) ReleaseWin(kv.second, true);
            ReleaseBackground();
            if (curTex_) glDeleteTextures(1, &curTex_);
            if (compTex_) glDeleteTextures(1, &compTex_);
            if (crtTex_) glDeleteTextures(1, &crtTex_);
            if (compFbo_ && p_glDeleteFramebuffers) p_glDeleteFramebuffers(1, &compFbo_);
            if (crtFbo_ && p_glDeleteFramebuffers) p_glDeleteFramebuffers(1, &crtFbo_);
            if (prog_ && p_glDeleteProgram) p_glDeleteProgram(prog_);
            glXMakeCurrent(dpy_, None, nullptr);
            glXDestroyContext(dpy_, ctx_);
        } else {
            for (auto& kv : wins_) ReleaseWin(kv.second, false);
        }
        ctx_ = nullptr;
        curTex_ = compTex_ = crtTex_ = 0; compFbo_ = crtFbo_ = 0; prog_ = 0; crtDiv_ = 0;
        wins_.clear(); stack_.clear();
        if (ov_) { XDestroyWindow(dpy_, ov_); ov_ = 0; }
        if (colormap_) { XFreeColormap(dpy_, colormap_); colormap_ = 0; }
        if (redirected_) { XCompositeUnredirectSubwindows(dpy_, root_, CompositeRedirectAutomatic); redirected_ = false; }
        XSync(dpy_, False);
        if (active_) Log("X11: kapandı");
        active_ = false;
        retryAt_ = NowSeconds() + 0.3;
    }

    bool FindPixmapConfigs() {
        int n = 0;
        GLXFBConfig* cfgs = glXGetFBConfigs(dpy_, scr_, &n);
        cfg24_ = cfg32_ = nullptr;
        for (int i = 0; i < n; i++) {
            XVisualInfo* v = glXGetVisualFromFBConfig(dpy_, cfgs[i]);
            if (!v) continue;
            int depth = v->depth;
            XFree(v);
            if (depth != 24 && depth != 32) continue;
            int val = 0;
            glXGetFBConfigAttrib(dpy_, cfgs[i], GLX_DRAWABLE_TYPE, &val);
            if (!(val & GLX_PIXMAP_BIT)) continue;
            glXGetFBConfigAttrib(dpy_, cfgs[i], GLX_BIND_TO_TEXTURE_TARGETS_EXT, &val);
            if (!(val & GLX_TEXTURE_2D_BIT_EXT)) continue;
            int rgba = 0, rgb = 0, yinv = 0;
            glXGetFBConfigAttrib(dpy_, cfgs[i], GLX_BIND_TO_TEXTURE_RGBA_EXT, &rgba);
            glXGetFBConfigAttrib(dpy_, cfgs[i], GLX_BIND_TO_TEXTURE_RGB_EXT, &rgb);
            glXGetFBConfigAttrib(dpy_, cfgs[i], GLX_Y_INVERTED_EXT, &yinv);
            if (depth == 32 && rgba && !cfg32_) { cfg32_ = cfgs[i]; yinv32_ = yinv; }
            if (depth == 24 && (rgb || rgba) && !cfg24_) { cfg24_ = cfgs[i]; yinv24_ = yinv; rgb24_ = rgb != 0; }
        }
        if (cfgs) XFree(cfgs);
        return cfg24_ != nullptr;   // 32 bit (saydam) pencereler olmadan da çalışabiliriz
    }

    bool Compile(GLuint sh, const char* src, std::string& err) {
        p_glShaderSource(sh, 1, &src, nullptr);
        p_glCompileShader(sh);
        GLint ok = 0; p_glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[4096] = {}; p_glGetShaderInfoLog(sh, sizeof log, nullptr, log); err = std::string("Shader derlenemedi:\n") + log; return false; }
        return true;
    }

    bool BuildProgram(std::string& err) {
        GLuint vs = p_glCreateShader(GL_VERTEX_SHADER), fs = p_glCreateShader(GL_FRAGMENT_SHADER);
        std::string fsrc = FragmentSource();
        if (!Compile(vs, kVertexSrc, err) || !Compile(fs, fsrc.c_str(), err)) return false;
        prog_ = p_glCreateProgram();
        p_glAttachShader(prog_, vs); p_glAttachShader(prog_, fs);
        p_glLinkProgram(prog_);
        p_glDeleteShader(vs); p_glDeleteShader(fs);
        GLint ok = 0; p_glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
        if (!ok) { char log[4096] = {}; p_glGetProgramInfoLog(prog_, sizeof log, nullptr, log); err = std::string("Shader bağlanamadı:\n") + log; return false; }
        return true;
    }

    GLuint MakeTargetTexture(int w, int h) {
        GLuint t;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        return t;
    }

    bool CreateCompositeTarget(std::string& err) {
        compTex_ = MakeTargetTexture(rootW_, rootH_);
        p_glGenFramebuffers(1, &compFbo_);
        p_glBindFramebuffer(GL_FRAMEBUFFER, compFbo_);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, compTex_, 0);
        bool ok = p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ok) err = "Ekran boyutunda çizim hedefi oluşturulamadı.";
        return ok;
    }

    // "Hızlı" kalite: yüksek DPI ekranda CRT geçişini yarım çözünürlükte çiz, sonra büyüt
    void EnsureCrtTarget(int div) {
        if (div == crtDiv_) return;
        if (crtTex_) { glDeleteTextures(1, &crtTex_); crtTex_ = 0; }
        if (crtFbo_) { p_glDeleteFramebuffers(1, &crtFbo_); crtFbo_ = 0; }
        crtDiv_ = div;
        if (div <= 1) return;
        crtTex_ = MakeTargetTexture(rootW_ / div, rootH_ / div);
        p_glGenFramebuffers(1, &crtFbo_);
        p_glBindFramebuffer(GL_FRAMEBUFFER, crtFbo_);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, crtTex_, 0);
        if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteTextures(1, &crtTex_); p_glDeleteFramebuffers(1, &crtFbo_);
            crtTex_ = 0; crtFbo_ = 0; crtDiv_ = 1;
        }
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void QueryMonitors() {
        monitors_.clear();
        if (hasRandr_) {
            int n = 0;
            XRRMonitorInfo* m = XRRGetMonitors(dpy_, root_, True, &n);
            for (int i = 0; i < n; i++) monitors_.push_back({ m[i].x, m[i].y, m[i].width, m[i].height });
            if (m) XRRFreeMonitors(m);
        }
        if (monitors_.empty()) monitors_.push_back({ 0, 0, rootW_, rootH_ });
    }

    void LoadDpi() {
        dpiScale_ = 1.0;
        char* rms = XResourceManagerString(dpy_);
        if (rms) {
            XrmInitialize();
            XrmDatabase db = XrmGetStringDatabase(rms);
            if (db) {
                char* type = nullptr; XrmValue val;
                if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &val) && val.addr) dpiScale_ = atof(val.addr) / 96.0;
                XrmDestroyDatabase(db);
            }
        }
        if (const char* gs = getenv("GDK_SCALE")) { double s = atof(gs); if (s >= 1) dpiScale_ = std::max(dpiScale_, s); }
        if (!(dpiScale_ >= 1.0)) dpiScale_ = 1.0;
    }

    // --- Pencere takibi ---------------------------------------------------------------------
    void AddWin(Window w) {
        if (w == ov_ || wins_.count(w)) return;
        XWindowAttributes a;
        int before = g_xerrors;
        if (!XGetWindowAttributes(dpy_, w, &a) || g_xerrors != before) return;
        WinInfo wi;
        wi.id = w;
        wi.x = a.x; wi.y = a.y; wi.w = a.width; wi.h = a.height; wi.bw = a.border_width;
        wi.depth = a.depth;
        wi.inputOnly = a.c_class == InputOnly;
        wi.viewable = a.map_state == IsViewable;
        if (!wi.inputOnly) {
            wi.damage = XDamageCreate(dpy_, w, XDamageReportNonEmpty);
            XSelectInput(dpy_, w, PropertyChangeMask);   // saydamlık özelliği için
            wi.opacity = ReadOpacity(w);
        }
        wins_[w] = wi;
        stackDirty_ = true;
    }

    float ReadOpacity(Window w) {
        static Atom a = XInternAtom(dpy_, "_NET_WM_WINDOW_OPACITY", False);
        Atom type; int fmt; unsigned long n, after; unsigned char* data = nullptr;
        float op = 1.0f;
        if (XGetWindowProperty(dpy_, w, a, 0, 1, False, XA_CARDINAL, &type, &fmt, &n, &after, &data) == Success && data && n == 1)
            op = (float)(*(unsigned long*)data & 0xFFFFFFFFul) / 4294967295.0f;
        if (data) XFree(data);
        return op;
    }

    void ReleaseWin(WinInfo& wi, bool haveCtx) {
        if (haveCtx) {
            if (wi.bound && wi.glxpix) p_glXReleaseTexImageEXT(dpy_, wi.glxpix, GLX_FRONT_LEFT_EXT);
            if (wi.tex) glDeleteTextures(1, &wi.tex);
        }
        if (wi.glxpix) glXDestroyPixmap(dpy_, wi.glxpix);
        if (wi.pix) XFreePixmap(dpy_, wi.pix);
        if (wi.damage) XDamageDestroy(dpy_, wi.damage);
        wi.damage = 0; wi.glxpix = 0; wi.pix = 0; wi.tex = 0; wi.bound = false;
    }

    void UnbindPixmap(WinInfo& wi) {
        if (wi.bound && wi.glxpix) p_glXReleaseTexImageEXT(dpy_, wi.glxpix, GLX_FRONT_LEFT_EXT);
        if (wi.glxpix) glXDestroyPixmap(dpy_, wi.glxpix);
        if (wi.pix) XFreePixmap(dpy_, wi.pix);
        wi.glxpix = 0; wi.pix = 0; wi.bound = false;
    }

    void BindPixmap(WinInfo& wi) {
        UnbindPixmap(wi);
        if (!wi.viewable || wi.inputOnly || wi.w <= 0 || wi.h <= 0) return;
        GLXFBConfig cfg = wi.depth == 32 ? cfg32_ : (wi.depth == 24 ? cfg24_ : nullptr);
        if (!cfg) {
            static int logged = 0;
            if (logged++ < 5) Log("X11: %d bit derinlikli pencere atlandı", wi.depth);
            return;
        }
        int before = g_xerrors;
        wi.pix = XCompositeNameWindowPixmap(dpy_, wi.id);
        int fmt = wi.depth == 32 ? GLX_TEXTURE_FORMAT_RGBA_EXT : (rgb24_ ? GLX_TEXTURE_FORMAT_RGB_EXT : GLX_TEXTURE_FORMAT_RGBA_EXT);
        int attrs[] = { GLX_TEXTURE_TARGET_EXT, GLX_TEXTURE_2D_EXT, GLX_TEXTURE_FORMAT_EXT, fmt, None };
        wi.glxpix = glXCreatePixmap(dpy_, cfg, wi.pix, attrs);
        XSync(dpy_, False);
        if (g_xerrors != before || !wi.glxpix) {   // pencere bu arada kapanmış/gizlenmiş olabilir
            if (wi.glxpix) glXDestroyPixmap(dpy_, wi.glxpix);
            if (wi.pix) XFreePixmap(dpy_, wi.pix);
            wi.glxpix = 0; wi.pix = 0;
            return;
        }
        wi.yInverted = wi.depth == 32 ? yinv32_ : yinv24_;
        wi.argb = wi.depth == 32;
        if (!wi.tex) {
            glGenTextures(1, &wi.tex);
            glBindTexture(GL_TEXTURE_2D, wi.tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        wi.dirty = true;
        contentDirty_ = true;
    }

    void RemoveWin(Window w) {
        auto it = wins_.find(w);
        if (it == wins_.end()) return;
        ReleaseWin(it->second, ctx_ != nullptr);
        wins_.erase(it);
        stackDirty_ = true;
        contentDirty_ = true;
    }

    void RefreshStack() {
        if (!stackDirty_) return;
        stackDirty_ = false;
        Window r, parent, *children = nullptr;
        unsigned n = 0;
        if (!XQueryTree(dpy_, root_, &r, &parent, &children, &n)) return;
        stack_.clear();
        for (unsigned i = 0; i < n; i++) {
            if (children[i] == ov_) continue;
            if (!wins_.count(children[i])) AddWin(children[i]);
            if (wins_.count(children[i])) stack_.push_back(children[i]);
        }
        topIsUs_ = n > 0 && children[n - 1] == ov_;
        if (children) XFree(children);
        contentDirty_ = true;
    }

    void KeepOnTop() {
        // Başka bir pencere (menü, bildirim, ekran koruyucu) üste çıktıysa tekrar en üste geç.
        // İki pencere birbirini sürekli üste itmesin diye en fazla saniyede 10 kez.
        if (topIsUs_ || !ov_) return;
        double now = NowSeconds();
        if (now - lastRaise_ < 0.1) return;
        lastRaise_ = now;
        XRaiseWindow(dpy_, ov_);
        XFlush(dpy_);
    }

    void ReleaseBackground() {
        if (bgBound_ && bgGlx_) p_glXReleaseTexImageEXT(dpy_, bgGlx_, GLX_FRONT_LEFT_EXT);
        if (bgGlx_) glXDestroyPixmap(dpy_, bgGlx_);
        if (bgTex_) glDeleteTextures(1, &bgTex_);
        bgGlx_ = 0; bgTex_ = 0; bgBound_ = false;
    }

    // Masaüstü arka planı (derleyici yokken pencere yöneticileri root'a pixmap olarak koyar)
    void UpdateBackground() {
        ReleaseBackground();
        Pixmap pm = 0;
        for (const char* name : { "_XROOTPMAP_ID", "ESETROOT_PMAP_ID" }) {
            Atom a = XInternAtom(dpy_, name, True);
            if (a == None) continue;
            Atom type; int fmt; unsigned long n, after; unsigned char* data = nullptr;
            if (XGetWindowProperty(dpy_, root_, a, 0, 1, False, XA_PIXMAP, &type, &fmt, &n, &after, &data) == Success && data && n == 1)
                pm = *(Pixmap*)data;
            if (data) XFree(data);
            if (pm) break;
        }
        if (!pm) return;
        Window r; int x, y; unsigned w, h, bw, depth;
        int before = g_xerrors;
        if (!XGetGeometry(dpy_, pm, &r, &x, &y, &w, &h, &bw, &depth) || g_xerrors != before) return;
        GLXFBConfig cfg = depth == 32 ? cfg32_ : (depth == 24 ? cfg24_ : nullptr);
        if (!cfg) return;
        int fmt = depth == 32 ? GLX_TEXTURE_FORMAT_RGBA_EXT : (rgb24_ ? GLX_TEXTURE_FORMAT_RGB_EXT : GLX_TEXTURE_FORMAT_RGBA_EXT);
        int attrs[] = { GLX_TEXTURE_TARGET_EXT, GLX_TEXTURE_2D_EXT, GLX_TEXTURE_FORMAT_EXT, fmt, None };
        bgGlx_ = glXCreatePixmap(dpy_, cfg, pm, attrs);
        XSync(dpy_, False);
        if (g_xerrors != before) { if (bgGlx_) glXDestroyPixmap(dpy_, bgGlx_); bgGlx_ = 0; return; }
        bgW_ = w; bgH_ = h;
        bgYInv_ = depth == 32 ? yinv32_ : yinv24_;
        glGenTextures(1, &bgTex_);
        glBindTexture(GL_TEXTURE_2D, bgTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        p_glXBindTexImageEXT(dpy_, bgGlx_, GLX_FRONT_LEFT_EXT, nullptr);
        bgBound_ = true;
        contentDirty_ = true;
    }

    // --- Olaylar ----------------------------------------------------------------------------
    void HandleEvent(XEvent& e) {
        if (e.type == KeyPress) {
            unsigned mods = e.xkey.state & (ControlMask | Mod1Mask | ShiftMask);
            if (e.xkey.keycode == keycode_ && mods == (ControlMask | Mod1Mask | ShiftMask))
                PostToMain([] { SetFilterEnabled(!FilterEnabled()); });
            return;
        }
        if (e.type == damageEv_ + XDamageNotify) {
            auto* de = (XDamageNotifyEvent*)&e;
            XDamageSubtract(dpy_, de->damage, None, None);
            auto it = wins_.find(de->drawable);
            if (it != wins_.end()) { it->second.dirty = true; contentDirty_ = true; }
            return;
        }
        if (e.type == fixesEv_ + XFixesCursorNotify) { cursorChanged_ = true; return; }
        if (hasRandr_ && e.type == randrEv_ + RRScreenChangeNotify) {
            XRRUpdateConfiguration(&e);
            if (active_) rebuildAt_ = NowSeconds() + 0.5;
            return;
        }
        if (!active_) return;
        switch (e.type) {
        case CreateNotify:
            if (e.xcreatewindow.parent == root_) AddWin(e.xcreatewindow.window);
            break;
        case DestroyNotify:
            RemoveWin(e.xdestroywindow.window);
            break;
        case ReparentNotify:
            if (e.xreparent.parent == root_) AddWin(e.xreparent.window);
            else RemoveWin(e.xreparent.window);
            break;
        case MapNotify: {
            auto it = wins_.find(e.xmap.window);
            if (it == wins_.end()) { if (e.xmap.event == root_) AddWin(e.xmap.window); it = wins_.find(e.xmap.window); }
            if (it != wins_.end()) { it->second.viewable = true; BindPixmap(it->second); }
            stackDirty_ = true;
            break;
        }
        case UnmapNotify: {
            auto it = wins_.find(e.xunmap.window);
            if (it != wins_.end()) { it->second.viewable = false; UnbindPixmap(it->second); }
            stackDirty_ = true;
            contentDirty_ = true;
            break;
        }
        case ConfigureNotify: {
            if (e.xconfigure.window == root_) {
                if (e.xconfigure.width != rootW_ || e.xconfigure.height != rootH_) rebuildAt_ = NowSeconds() + 0.5;
                break;
            }
            auto it = wins_.find(e.xconfigure.window);
            if (it != wins_.end()) {
                WinInfo& wi = it->second;
                bool resized = wi.w != e.xconfigure.width || wi.h != e.xconfigure.height || wi.bw != e.xconfigure.border_width;
                wi.x = e.xconfigure.x; wi.y = e.xconfigure.y;
                wi.w = e.xconfigure.width; wi.h = e.xconfigure.height; wi.bw = e.xconfigure.border_width;
                if (resized) BindPixmap(wi);   // boyut değişince yeni pixmap gerekir
            }
            stackDirty_ = true;
            contentDirty_ = true;
            break;
        }
        case CirculateNotify:
            stackDirty_ = true;
            break;
        case PropertyNotify: {
            static Atom rootpmap = XInternAtom(dpy_, "_XROOTPMAP_ID", False);
            static Atom opacity = XInternAtom(dpy_, "_NET_WM_WINDOW_OPACITY", False);
            if (e.xproperty.window == root_ && e.xproperty.atom == rootpmap) UpdateBackground();
            else if (e.xproperty.atom == opacity) {
                auto it = wins_.find(e.xproperty.window);
                if (it != wins_.end()) { it->second.opacity = ReadOpacity(it->first); contentDirty_ = true; }
            }
            break;
        }
        case Expose:
            contentDirty_ = true;
            break;
        }
    }

    // --- İmleç ------------------------------------------------------------------------------
    void UpdateCursorHiding(const CRTParams& p) {
        bool want = active_ && p.warp;
        if (want == cursorHidden_) return;
        if (want) XFixesHideCursor(dpy_, root_); else XFixesShowCursor(dpy_, root_);
        XFlush(dpy_);
        cursorHidden_ = want;
        cursorChanged_ = true;
    }

    void QueryPointer() {
        Window r, c; int rx, ry, wx, wy; unsigned mask;
        if (XQueryPointer(dpy_, root_, &r, &c, &rx, &ry, &wx, &wy, &mask)) { ptrX_ = rx; ptrY_ = ry; }
    }

    void UpdateCursorTexture() {
        if (!cursorChanged_) return;
        cursorChanged_ = false;
        XFixesCursorImage* img = XFixesGetCursorImage(dpy_);
        if (!img) return;
        curW_ = img->width; curH_ = img->height;
        curHotX_ = img->xhot; curHotY_ = img->yhot;
        // Uygulama imleci gizlediyse (video, oyun) görüntü tamamen saydamdır: hiçbir şey çizmeyiz
        std::vector<uint32_t> px(curW_ * curH_);
        bool any = false;
        for (int i = 0; i < curW_ * curH_; i++) { px[i] = (uint32_t)img->pixels[i]; any |= (px[i] >> 24) != 0; }  // pixels: unsigned long
        curVisible_ = any && curW_ > 0 && curH_ > 0;
        glBindTexture(GL_TEXTURE_2D, curTex_);
        if (curW_ > 0 && curH_ > 0)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, curW_, curH_, 0, GL_BGRA, GL_UNSIGNED_BYTE, px.data());
        XFree(img);
    }

    // --- Çizim ------------------------------------------------------------------------------
    void Composite() {
        RefreshStack();
        p_glBindFramebuffer(GL_FRAMEBUFFER, compFbo_);
        glViewport(0, 0, rootW_, rootH_);
        glMatrixMode(GL_PROJECTION); glLoadIdentity();
        glOrtho(0, rootW_, rootH_, 0, -1, 1);   // X koordinatları: sol üst orijin
        glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        p_glUseProgram(0);
        p_glActiveTexture(GL_TEXTURE0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

        auto quad = [](float x, float y, float w, float h, bool yinv) {
            float t0 = yinv ? 0.f : 1.f, t1 = yinv ? 1.f : 0.f;
            glBegin(GL_TRIANGLE_STRIP);
            glTexCoord2f(0, t0); glVertex2f(x, y);
            glTexCoord2f(1, t0); glVertex2f(x + w, y);
            glTexCoord2f(0, t1); glVertex2f(x, y + h);
            glTexCoord2f(1, t1); glVertex2f(x + w, y + h);
            glEnd();
        };

        glDisable(GL_BLEND);
        glColor4f(1, 1, 1, 1);
        if (bgTex_) { glBindTexture(GL_TEXTURE_2D, bgTex_); quad(0, 0, bgW_, bgH_, bgYInv_); }

        for (Window w : stack_) {
            auto it = wins_.find(w);
            if (it == wins_.end()) continue;
            WinInfo& wi = it->second;
            if (!wi.viewable || !wi.glxpix || !wi.tex) continue;
            glBindTexture(GL_TEXTURE_2D, wi.tex);
            if (wi.dirty || !wi.bound) {
                // Pixmap içeriği değişti: yeniden bağla (sürücüler ancak böyle güncel içeriği garanti eder)
                if (wi.bound) p_glXReleaseTexImageEXT(dpy_, wi.glxpix, GLX_FRONT_LEFT_EXT);
                p_glXBindTexImageEXT(dpy_, wi.glxpix, GLX_FRONT_LEFT_EXT, nullptr);
                wi.bound = true;
                wi.dirty = false;
            }
            // X'in 32 bit (ARGB) görselleri önceden çarpılmış alfa kullanır. Yarı saydam istenen
            // pencerede renk ve alfa birlikte ölçeklenir (MODULATE), böylece ikisi de aynı formüle uyar.
            bool translucent = wi.opacity < 0.999f && (wi.argb || rgb24_);
            if (wi.argb || translucent) {
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                float o = translucent ? wi.opacity : 1.0f;
                glColor4f(o, o, o, o);
            } else {
                glDisable(GL_BLEND);
                glColor4f(1, 1, 1, 1);
            }
            quad(wi.x, wi.y, wi.w + 2 * wi.bw, wi.h + 2 * wi.bw, wi.yInverted);
        }
        glDisable(GL_BLEND);
        glDisable(GL_TEXTURE_2D);
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        contentDirty_ = false;
    }

    void SetU(const char* name, float v) { p_glUniform1f(p_glGetUniformLocation(prog_, name), v); }

    void Render(const CRTParams& p) {
        if (contentDirty_ || stackDirty_) Composite();
        UpdateCursorTexture();

        int div = p.renderScale >= 2.0 ? 1 : std::max(1, (int)std::floor(dpiScale_));
        EnsureCrtTarget(div);
        div = crtDiv_ > 1 ? crtDiv_ : 1;
        float shaderScale = (float)std::max(1.0, dpiScale_ / div);

        int want = p.fps30 ? 2 : 1;
        if (vsync_ && want != swapInterval_) {
            if (p_glXSwapIntervalEXT) p_glXSwapIntervalEXT(dpy_, ov_, want);
            else if (p_glXSwapIntervalMESA) p_glXSwapIntervalMESA(want);
            swapInterval_ = want;
        }

        p_glBindFramebuffer(GL_FRAMEBUFFER, div > 1 ? crtFbo_ : 0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        p_glUseProgram(prog_);
        p_glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, curTex_);
        p_glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, compTex_);
        p_glUniform1i(p_glGetUniformLocation(prog_, "tex"), 0);
        p_glUniform1i(p_glGetUniformLocation(prog_, "curTex"), 1);

        float tint[3]; TintRGB(p.tint, tint);
        SetU("time", (float)(NowSeconds() - startTime_));
        SetU("scale", shaderScale);
        SetU("curvature", p.curvature); SetU("scanline", p.scanline); SetU("mask", p.mask);
        SetU("pixelSize", p.pixelSize * shaderScale);
        SetU("flicker", p.flicker); SetU("flickerSpeed", p.flickerSpeed);
        SetU("vignette", p.vignette); SetU("chroma", p.chroma); SetU("bloom", p.bloom);
        SetU("noise", p.noise); SetU("brightness", p.brightness); SetU("saturation", p.saturation);
        SetU("rollBand", p.rollBand); SetU("cornerRadius", p.cornerRadius); SetU("mono", p.mono);
        SetU("tintR", tint[0]); SetU("tintG", tint[1]); SetU("tintB", tint[2]);
        SetU("jitter", p.jitter); SetU("warp", p.warp ? 1.f : 0.f);

        int fbH = rootH_ / div;
        for (const Monitor& m : monitors_) {
            int vx = m.x / div, vw = m.w / div, vh = m.h / div;
            int vy = fbH - (m.y / div) - vh;   // GL: alt kenar orijin
            glViewport(vx, vy, vw, vh);
            p_glUniform2f(p_glGetUniformLocation(prog_, "vpOrigin"), (float)vx, (float)vy);
            p_glUniform2f(p_glGetUniformLocation(prog_, "uRes"), (float)vw, (float)vh);
            p_glUniform4f(p_glGetUniformLocation(prog_, "srcRect"),
                          (float)m.x / rootW_, (float)m.y / rootH_, (float)m.w / rootW_, (float)m.h / rootH_);
            bool cur = cursorHidden_ && curVisible_ &&
                       ptrX_ >= m.x && ptrX_ < m.x + m.w && ptrY_ >= m.y && ptrY_ < m.y + m.h;
            SetU("curOn", cur ? 1.f : 0.f);
            if (cur) {
                SetU("curX", (float)(ptrX_ - m.x - curHotX_) / m.w);
                SetU("curY", (float)(ptrY_ - m.y - curHotY_) / m.h);
                SetU("curW", (float)curW_ / m.w);
                SetU("curH", (float)curH_ / m.h);
            }
            glBegin(GL_TRIANGLE_STRIP);
            glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(-1, 1); glVertex2f(1, 1);
            glEnd();
        }
        p_glUseProgram(0);

        if (div > 1) {
            p_glBindFramebuffer(GL_READ_FRAMEBUFFER, crtFbo_);
            p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glViewport(0, 0, rootW_, rootH_);
            p_glBlitFramebuffer(0, 0, rootW_ / div, rootH_ / div, 0, 0, rootW_, rootH_, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        glXSwapBuffers(dpy_, ov_);
    }

    // --- Durum ------------------------------------------------------------------------------
    Display* dpy_ = nullptr;
    int scr_ = 0;
    Window root_ = 0, ov_ = 0;
    Colormap colormap_ = 0;
    int rootW_ = 0, rootH_ = 0;
    int damageEv_ = 0, fixesEv_ = 0, randrEv_ = 0;
    bool hasRandr_ = false;
    KeyCode keycode_ = 0;

    std::thread thread_;
    std::atomic<bool> quit_{false}, want_{false};
    bool active_ = false, redirected_ = false;
    double retryAt_ = 0, rebuildAt_ = 0;

    GLXContext ctx_ = nullptr;
    GLXFBConfig cfg24_ = nullptr, cfg32_ = nullptr;
    int yinv24_ = 0, yinv32_ = 0;
    bool rgb24_ = true;
    bool vsync_ = false;
    int swapInterval_ = 1;
    GLuint prog_ = 0, compFbo_ = 0, compTex_ = 0, crtFbo_ = 0, crtTex_ = 0;
    int crtDiv_ = 0;
    double dpiScale_ = 1.0;
    std::vector<Monitor> monitors_;

    std::unordered_map<Window, WinInfo> wins_;
    std::vector<Window> stack_;
    bool stackDirty_ = true, contentDirty_ = true, topIsUs_ = false;
    double lastRaise_ = 0;

    GLXPixmap bgGlx_ = 0; GLuint bgTex_ = 0; int bgW_ = 0, bgH_ = 0; bool bgBound_ = false; int bgYInv_ = 0;

    GLuint curTex_ = 0;
    int curW_ = 0, curH_ = 0, curHotX_ = 0, curHotY_ = 0;
    bool cursorHidden_ = false, cursorChanged_ = true, curVisible_ = false;
    int ptrX_ = 0, ptrY_ = 0, lastPtrX_ = -1, lastPtrY_ = -1;

    uint64_t lastVer_ = 0;
    double lastRender_ = 0, startTime_ = NowSeconds(), fpsStart_ = 0;
    int frames_ = 0;
};

} // namespace

Backend* CreateX11Backend() { return new X11Backend(); }
