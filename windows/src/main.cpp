// CRT filtresi - Windows sürümü
// Bildirim alanı (tray) simgesi, Ctrl+Alt+Shift+C kısayolu, monitör başına kaplama, ayarlar penceresi.
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <commctrl.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <mutex>
#include <memory>
#include <vector>
#include <cstdarg>
#include <cstdio>
#include "app.h"
#include "overlay.h"
#include "cursor.h"
#include "settings_ui.h"

using Microsoft::WRL::ComPtr;

#define WM_TRAY (WM_APP + 1)
enum {
    ID_TOGGLE = 100, ID_SETTINGS, ID_QUIT, ID_PRESET_BASE = 200,
    TIMER_WATCH = 1, TIMER_REBUILD = 2, HOTKEY_TOGGLE = 1
};

static HINSTANCE g_inst;
static HWND g_msgWnd;
static NOTIFYICONDATAW g_tray = {};
static std::vector<std::unique_ptr<Overlay>> g_overlays;
static bool g_enabled = false;
static double g_builtScale = 0;

// ---------------------------------------------------------------------------------------------
// Ayarlar (thread-safe)
static std::mutex g_paramsMutex;
static CRTParams g_params;
static uint64_t g_paramsVersion = 1;

CRTParams GetParams(uint64_t* version) {
    std::lock_guard<std::mutex> l(g_paramsMutex);
    if (version) *version = g_paramsVersion;
    return g_params;
}

void SetParams(const CRTParams& p) {
    {
        std::lock_guard<std::mutex> l(g_paramsMutex);
        g_params = p;
        g_paramsVersion++;
    }
    SaveParams(p);
    if (g_msgWnd) PostMessageW(g_msgWnd, WM_APP + 2, 0, 0);   // imleç/kalite durumunu güncelle
}

double NowSeconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / freq.QuadPart;
}

// ---------------------------------------------------------------------------------------------
// Günlük
static std::mutex g_logMutex;
static std::wstring LogPath() {
    wchar_t path[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path);
    std::wstring dir = std::wstring(path) + L"\\CRT";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\CRT.log";
}

void Log(const wchar_t* fmt, ...) {
    wchar_t msg[1024];
    va_list ap; va_start(ap, fmt);
    vswprintf(msg, 1024, fmt, ap);
    va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t line[1200];
    swprintf(line, 1200, L"%02d:%02d:%02d.%03d %s\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
    std::lock_guard<std::mutex> l(g_logMutex);
    FILE* f = _wfopen(LogPath().c_str(), L"a, ccs=UTF-8");
    if (f) { fputws(line, f); fclose(f); }
}

// ---------------------------------------------------------------------------------------------
// İmleç: filtre açık ve "Görüntüyü bük" açıkken gerçek imleç gizlenir, bükülmüş imleç çizilir
static bool g_sessionLocked = false;
static void UpdateCursorHiding() {
    bool want = g_enabled && GetParams().warp && !g_sessionLocked;
    SetSystemCursorsHidden(want);
}

// ---------------------------------------------------------------------------------------------
// Aç / kapat
static void StopOverlays() {
    for (auto& o : g_overlays) o->Stop();
    g_overlays.clear();
}

static bool StartOverlays(std::wstring& error) {
    StopOverlays();
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) { error = L"DXGI başlatılamadı"; return false; }
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++) {
        ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; o++) {
            DXGI_OUTPUT_DESC d;
            out->GetDesc(&d);
            ComPtr<IDXGIOutput1> out1;
            if (!d.AttachedToDesktop || FAILED(out.As(&out1))) continue;
            auto ov = std::make_unique<Overlay>(adapter, out1, d.Monitor, d.DesktopCoordinates);
            if (!ov->Start(g_inst, error)) { StopOverlays(); return false; }
            g_overlays.push_back(std::move(ov));
        }
    }
    if (g_overlays.empty()) { error = L"Ekran bulunamadı"; return false; }
    g_builtScale = GetParams().renderScale;
    return true;
}

static void UpdateTray() {
    wcscpy_s(g_tray.szTip, g_enabled ? L"CRT filtresi: açık" : L"CRT filtresi: kapalı");
    Shell_NotifyIconW(NIM_MODIFY, &g_tray);
}

static void SetEnabled(bool on) {
    if (on == g_enabled) return;
    if (on) {
        std::wstring err;
        if (!StartOverlays(err)) {
            MessageBoxW(nullptr, err.c_str(), L"CRT başlatılamadı", MB_ICONERROR);
            return;
        }
        g_enabled = true;
        Log(L"filtre açıldı (%d ekran)", (int)g_overlays.size());
    } else {
        StopOverlays();
        g_enabled = false;
        Log(L"filtre kapatıldı");
    }
    UpdateCursorHiding();
    UpdateTray();
}

static void Rebuild() {
    if (!g_enabled) return;
    g_enabled = false;
    StopOverlays();
    SetEnabled(true);
}

// ---------------------------------------------------------------------------------------------
static void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g_enabled ? MF_CHECKED : 0), ID_TOGGLE, L"CRT Filtresi\tCtrl+Alt+Shift+C");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    HMENU presets = CreatePopupMenu();
    for (int i = 0; i < (int)Preset::Count; i++)
        AppendMenuW(presets, MF_STRING, ID_PRESET_BASE + i, PresetName((Preset)i));
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)presets, L"Hazır Ayarlar");
    AppendMenuW(menu, MF_STRING, ID_SETTINGS, L"Ayarlar…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_QUIT, L"Çıkış");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_msgWnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_msgWnd, nullptr);
    PostMessageW(g_msgWnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

static void Quit() {
    SetEnabled(false);
    RestoreSystemCursors();
    Shell_NotifyIconW(NIM_DELETE, &g_tray);
    PostQuitMessage(0);
}

static LRESULT CALLBACK MsgWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    switch (m) {
    case WM_TRAY:
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP) ShowTrayMenu();
        else if (LOWORD(l) == WM_LBUTTONDBLCLK) ShowSettingsWindow(g_inst);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == ID_TOGGLE) SetEnabled(!g_enabled);
        else if (id == ID_SETTINGS) ShowSettingsWindow(g_inst);
        else if (id == ID_QUIT) Quit();
        else if (id >= ID_PRESET_BASE && id < ID_PRESET_BASE + (int)Preset::Count) {
            CRTParams cur = GetParams();
            CRTParams p = PresetParams((Preset)(id - ID_PRESET_BASE));
            p.renderScale = cur.renderScale;   // kalite ve FPS hazır ayardan değil kullanıcıdan gelir
            p.fps30 = cur.fps30;
            SetParams(p);
            RefreshSettingsWindow();
            if (!g_enabled) SetEnabled(true);
        }
        return 0;
    }
    case WM_HOTKEY:
        if (w == HOTKEY_TOGGLE) SetEnabled(!g_enabled);
        return 0;
    case WM_APP + 2:   // ayar değişti
        UpdateCursorHiding();
        if (g_enabled && GetParams().renderScale != g_builtScale) {
            KillTimer(h, TIMER_REBUILD);
            SetTimer(h, TIMER_REBUILD, 300, nullptr);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        KillTimer(h, TIMER_REBUILD);
        SetTimer(h, TIMER_REBUILD, 800, nullptr);
        return 0;
    case WM_TIMER:
        if (w == TIMER_REBUILD) { KillTimer(h, TIMER_REBUILD); Log(L"ekranlar/kalite değişti, yeniden kuruluyor"); Rebuild(); }
        else if (w == TIMER_WATCH) { for (auto& o : g_overlays) o->KeepOnTop(); }
        return 0;
    case WM_WTSSESSION_CHANGE:
        // Kilit ekranında boş imleç kalmasın
        if (w == WTS_SESSION_LOCK) { g_sessionLocked = true; UpdateCursorHiding(); }
        else if (w == WTS_SESSION_UNLOCK) { g_sessionLocked = false; UpdateCursorHiding(); }
        return 0;
    case WM_ENDSESSION:
        RestoreSystemCursors();
        return 0;
    default:
        if (m == taskbarCreated) Shell_NotifyIconW(NIM_ADD, &g_tray);   // Explorer yeniden başladıysa
        return DefWindowProcW(h, m, w, l);
    }
}

static LRESULT CALLBACK OverlayWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    // Ekran ölçeği (%100 → %150 vb.) değişti: çözünürlük değişmediği için WM_DISPLAYCHANGE gelmeyebilir
    if (m == WM_DPICHANGED) { PostMessageW(g_msgWnd, WM_DISPLAYCHANGE, 0, 0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

static LONG WINAPI CrashHandler(EXCEPTION_POINTERS*) {
    RestoreSystemCursors();   // çökse bile imleçler boş kalmasın
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\CRTFilterSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"CRT zaten çalışıyor. Bildirim alanındaki simgeden kontrol edebilirsin.", L"CRT", MB_ICONINFORMATION);
        return 0;
    }

    // Önceki çalıştırma çöktüyse imleçleri geri getir
    RestoreSystemCursors();
    SetUnhandledExceptionFilter(CrashHandler);
    _wremove(LogPath().c_str());
    Log(L"CRT başladı");

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    g_params = LoadParams();

    WNDCLASSW oc = {};
    oc.lpfnWndProc = OverlayWndProc;
    oc.hInstance = inst;
    oc.lpszClassName = Overlay::kClassName;
    RegisterClassW(&oc);

    WNDCLASSW mc = {};
    mc.lpfnWndProc = MsgWndProc;
    mc.hInstance = inst;
    mc.lpszClassName = L"CRTMessageWindow";
    RegisterClassW(&mc);
    // Görünmez üst düzey pencere (oturum/ekran mesajlarını alabilmek için HWND_MESSAGE değil)
    g_msgWnd = CreateWindowExW(WS_EX_TOOLWINDOW, mc.lpszClassName, L"CRT", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);

    g_tray.cbSize = sizeof(g_tray);
    g_tray.hWnd = g_msgWnd;
    g_tray.uID = 1;
    g_tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_tray.uCallbackMessage = WM_TRAY;
    g_tray.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    if (!g_tray.hIcon) g_tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_tray.szTip, L"CRT filtresi");
    Shell_NotifyIconW(NIM_ADD, &g_tray);

    if (!RegisterHotKey(g_msgWnd, HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'C'))
        Log(L"Ctrl+Alt+Shift+C kısayolu kaydedilemedi (başka bir uygulama kullanıyor olabilir)");
    WTSRegisterSessionNotification(g_msgWnd, NOTIFY_FOR_THIS_SESSION);
    SetTimer(g_msgWnd, TIMER_WATCH, 250, nullptr);

    SetEnabled(true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsSettingsDialogMessage(&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    StopOverlays();
    RestoreSystemCursors();
    WTSUnRegisterSessionNotification(g_msgWnd);
    ReleaseMutex(single);
    return 0;
}
