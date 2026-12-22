// CRT filtresi - Windows sürümü
// Bildirim alanı (tray) simgesi, Ctrl+Alt+Shift+C kısayolu, monitör başına kaplama, ayarlar penceresi.
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <commctrl.h>
#include <dxgi1_2.h>
#include <mmsystem.h>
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
    ID_TOGGLE = 100, ID_SETTINGS, ID_QUIT, ID_STREAM, ID_CAPTURABLE, ID_PRESET_BASE = 200,
    TIMER_WATCH = 1, TIMER_REBUILD = 2, HOTKEY_TOGGLE = 1
};

static HINSTANCE g_inst;
static HWND g_msgWnd;
static NOTIFYICONDATAW g_tray = {};
static std::vector<std::unique_ptr<Overlay>> g_overlays;
static bool g_enabled = false;
static double g_builtScale = 0;
static bool g_builtStream = false;
static bool g_builtCapturable = true;
static bool g_uiAccess = false;        // "tam kapsama" kurulumu: Başlat menüsünün de üstündeyiz
static bool g_shellOnTop = false;      // Başlat/Arama/Alt+Tab açık ve bizim üstümüzde
static int g_rebuildTries = 0;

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
    if (g_msgWnd) PostMessageW(g_msgWnd, WM_CRT_PARAMS, 0, 0);   // imleç/kalite durumunu güncelle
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
    CRTParams p = GetParams();
    bool healthy = true;
    for (auto& o : g_overlays) healthy = healthy && o->Healthy();
    // Üstümüzde bir sistem menüsü varken veya yakalama kopukken gerçek imleci geri ver,
    // yoksa o bölgede hiç imleç görünmez.
    bool want = g_enabled && (p.warp || p.stream) && !g_sessionLocked && !g_shellOnTop && healthy;
    SetSystemCursorsHidden(want);
}

// Başlat menüsü, arama, bildirim merkezi ve Alt+Tab normal "her zaman üstte" katmanının üstündedir
static bool ShellSurfaceActive() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    wchar_t cls[128] = {};
    GetClassNameW(fg, cls, 128);
    if (!wcscmp(cls, L"XamlExplorerHostIslandWindow") || !wcscmp(cls, L"MultitaskingViewFrame")) return true;
    if (wcscmp(cls, L"Windows.UI.Core.CoreWindow")) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(h, 0, path, &n);
    CloseHandle(h);
    if (!ok) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    for (const wchar_t* s : { L"StartMenuExperienceHost.exe", L"SearchHost.exe", L"SearchApp.exe", L"ShellExperienceHost.exe" })
        if (!_wcsicmp(name, s)) return true;
    return false;
}

static void Watch() {
    for (auto& o : g_overlays) o->KeepOnTop();
    g_shellOnTop = !g_uiAccess && g_enabled && ShellSurfaceActive();
    UpdateCursorHiding();
}

// Yeni bir pencere/menü açılınca 100 ms beklemeden hemen üste dön (filtresiz "yanıp sönme" olmasın)
static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || !hwnd || !g_enabled) return;
    if (event == EVENT_SYSTEM_FOREGROUND) { Watch(); return; }
    static DWORD last = 0;
    DWORD now = GetTickCount();
    if (now - last < 30 || GetAncestor(hwnd, GA_ROOT) != hwnd) return;
    last = now;
    for (auto& o : g_overlays) o->KeepOnTop();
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
            // Yayın penceresi yalnızca ana ekran için
            MONITORINFO mi = { sizeof(mi) };
            bool primary = GetMonitorInfoW(d.Monitor, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
            if (!ov->Start(g_inst, g_msgWnd, primary && GetParams().stream, error)) { StopOverlays(); return false; }
            g_overlays.push_back(std::move(ov));
        }
    }
    if (g_overlays.empty()) { error = L"Ekran bulunamadı"; return false; }
    g_builtScale = GetParams().renderScale;
    g_builtStream = GetParams().stream;
    g_builtCapturable = GetParams().capturable;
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

// Uyku dönüşü / ekran değişiminde ekranlar bir süre hazır olmayabilir: birkaç kez dene
static void Rebuild() {
    if (!g_enabled) return;
    std::wstring err;
    if (StartOverlays(err)) {
        g_rebuildTries = 0;
    } else if (++g_rebuildTries < 8) {
        Log(L"yeniden kurulamadı (%s), tekrar denenecek", err.c_str());
        SetTimer(g_msgWnd, TIMER_REBUILD, 1500, nullptr);
    } else {
        g_rebuildTries = 0;
        g_enabled = false;
        UpdateTray();
        MessageBoxW(nullptr, err.c_str(), L"CRT yeniden başlatılamadı", MB_ICONERROR);
    }
    UpdateCursorHiding();
}

static void ToggleStream() {
    CRTParams p = GetParams();
    p.stream = !p.stream;
    SetParams(p);
    RefreshSettingsWindow();
}

// ---------------------------------------------------------------------------------------------
static void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g_enabled ? MF_CHECKED : 0), ID_TOGGLE, L"CRT Filtresi\tCtrl+Alt+Shift+C");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (GetParams().capturable ? MF_CHECKED : 0), ID_CAPTURABLE, L"Ekran paylaşımında görünsün");
    AppendMenuW(menu, MF_STRING | (GetParams().stream ? MF_CHECKED : 0), ID_STREAM, L"Yayın Penceresi (Discord / OBS)");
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
        else if (id == ID_STREAM) ToggleStream();
        else if (id == ID_CAPTURABLE) { CRTParams p = GetParams(); p.capturable = !p.capturable; SetParams(p); }
        else if (id >= ID_PRESET_BASE && id < ID_PRESET_BASE + (int)Preset::Count) {
            CRTParams cur = GetParams();
            CRTParams p = PresetParams((Preset)(id - ID_PRESET_BASE));
            p.renderScale = cur.renderScale;   // kalite ve FPS hazır ayardan değil kullanıcıdan gelir
            p.fps30 = cur.fps30;
            p.stream = cur.stream;
            p.capturable = cur.capturable;
            SetParams(p);
            RefreshSettingsWindow();
            if (!g_enabled) SetEnabled(true);
        }
        return 0;
    }
    case WM_HOTKEY:
        if (w == HOTKEY_TOGGLE) SetEnabled(!g_enabled);
        return 0;
    case WM_CRT_PARAMS:   // ayar değişti
        UpdateCursorHiding();
        if (g_enabled && (GetParams().renderScale != g_builtScale || GetParams().stream != g_builtStream || GetParams().capturable != g_builtCapturable)) {
            KillTimer(h, TIMER_REBUILD);
            SetTimer(h, TIMER_REBUILD, 300, nullptr);
        }
        return 0;
    case WM_CRT_REBUILD:
        KillTimer(h, TIMER_REBUILD);
        SetTimer(h, TIMER_REBUILD, 1000, nullptr);
        return 0;
    case WM_CRT_FAILED: {
        std::unique_ptr<std::wstring> err((std::wstring*)l);
        SetEnabled(false);
        MessageBoxW(nullptr, err->c_str(), L"CRT başlatılamadı", MB_ICONERROR);
        return 0;
    }
    case WM_CRT_SHOW:
        ShowSettingsWindow(g_inst);
        return 0;
    case WM_CRT_STREAMOFF:
        if (GetParams().stream) ToggleStream();
        return 0;
    case WM_POWERBROADCAST:
        if (w == PBT_APMRESUMEAUTOMATIC) { KillTimer(h, TIMER_REBUILD); SetTimer(h, TIMER_REBUILD, 2500, nullptr); }
        return TRUE;
    case WM_DISPLAYCHANGE:
        KillTimer(h, TIMER_REBUILD);
        SetTimer(h, TIMER_REBUILD, 800, nullptr);
        return 0;
    case WM_TIMER:
        if (w == TIMER_REBUILD) { KillTimer(h, TIMER_REBUILD); Log(L"ekranlar/kalite değişti, yeniden kuruluyor"); Rebuild(); }
        else if (w == TIMER_WATCH) Watch();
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

// Yayın penceresi: küçültülürse yayın durur, geri aç; kapatılırsa yayın modunu kapat
static LRESULT CALLBACK StreamWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) { PostMessageW(g_msgWnd, WM_CRT_STREAMOFF, 0, 0); return 0; }
    if (m == WM_SYSCOMMAND && (w & 0xFFF0) == SC_MINIMIZE) return 0;
    if (m == WM_SIZE && w == SIZE_MINIMIZED) { ShowWindowAsync(h, SW_SHOWNOACTIVATE); return 0; }
    return DefWindowProcW(h, m, w, l);
}

// Görev Yöneticisi'nden kapatılırsak imleçler boş kalmasın diye küçük bir bekçi süreç
static int RunWatchdog(DWORD pid) {
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (parent) { WaitForSingleObject(parent, INFINITE); CloseHandle(parent); }
    RestoreSystemCursors();
    return 0;
}

static void StartWatchdog() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --watchdog " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        Log(L"bekçi süreç başlatılamadı (%lu)", GetLastError());
    }
}

static bool HasUIAccess() {
    HANDLE token = nullptr;
    DWORD value = 0, len = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        GetTokenInformation(token, TokenUIAccess, &value, sizeof(value), &len);
        CloseHandle(token);
    }
    return value != 0;
}

static LONG WINAPI CrashHandler(EXCEPTION_POINTERS*) {
    RestoreSystemCursors();   // çökse bile imleçler boş kalmasın
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (cmdLine && !wcsncmp(cmdLine, L"--watchdog ", 11)) return RunWatchdog(wcstoul(cmdLine + 11, nullptr, 10));
    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\CRTFilterSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"CRTMessageWindow", nullptr);
        if (other) PostMessageW(other, WM_CRT_SHOW, 0, 0);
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

    WNDCLASSW sc = {};
    sc.lpfnWndProc = StreamWndProc;
    sc.hInstance = inst;
    sc.lpszClassName = Overlay::kStreamClassName;
    sc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassW(&sc);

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
    SetTimer(g_msgWnd, TIMER_WATCH, 100, nullptr);
    ChangeWindowMessageFilterEx(g_msgWnd, WM_CRT_SHOW, MSGFLT_ALLOW, nullptr);
    g_uiAccess = HasUIAccess();
    Log(L"tam kapsama (uiAccess): %s", g_uiAccess ? L"evet" : L"hayır");
    timeBeginPeriod(1);   // Sleep(1) gerçekten ~1 ms olsun (kare zamanlaması)
    StartWatchdog();
    HWINEVENTHOOK hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    HWINEVENTHOOK hookShow = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    SetEnabled(true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsSettingsDialogMessage(&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    StopOverlays();
    if (hookFg) UnhookWinEvent(hookFg);
    if (hookShow) UnhookWinEvent(hookShow);
    timeEndPeriod(1);
    RestoreSystemCursors();
    WTSUnRegisterSessionNotification(g_msgWnd);
    ReleaseMutex(single);
    return 0;
}
