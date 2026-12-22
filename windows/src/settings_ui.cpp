// Ayarlar penceresi - macOS sürümündeki SettingsView ile aynı bölümler, kaydırıcılar ve ↺ düğmeleri
#include "settings_ui.h"
#include "app.h"
#include <commctrl.h>
#include <cmath>
#include <cstdio>

namespace {

struct Row {
    const wchar_t* title;
    double CRTParams::* field;
    double min, max, step;      // step 0 = serbest
    const wchar_t* fmt;
};

// Bölüm başlıkları: field == nullptr
const Row kRows[] = {
    { L"Tüp", nullptr, 0, 0, 0, nullptr },
    { L"Kavis",               &CRTParams::curvature,    0, 1,    0,   L"%.2f" },
    { L"Köşe yuvarlaklığı",   &CRTParams::cornerRadius, 0, 1,    0,   L"%.2f" },
    { L"Vinyet",              &CRTParams::vignette,     0, 1.5,  0,   L"%.2f" },
    { L"Görüntü", nullptr, 0, 0, 0, nullptr },
    { L"Piksel boyutu",       &CRTParams::pixelSize,    1, 8,    0.5, L"%.1f" },
    { L"Tarama çizgisi",      &CRTParams::scanline,     0, 1,    0,   L"%.2f" },
    { L"Gölge maskesi (RGB)", &CRTParams::mask,         0, 1,    0,   L"%.2f" },
    { L"Renk sapması",        &CRTParams::chroma,       0, 1,    0,   L"%.2f" },
    { L"Parlama (bloom)",     &CRTParams::bloom,        0, 1,    0,   L"%.2f" },
    { L"Parlaklık",           &CRTParams::brightness,   0.5, 1.8, 0,  L"%.2f" },
    { L"Doygunluk",           &CRTParams::saturation,   0, 2,    0,   L"%.2f" },
    { L"Analog kusurlar", nullptr, 0, 0, 0, nullptr },
    { L"Titreme (flicker)",   &CRTParams::flicker,      0, 1,    0,   L"%.2f" },
    { L"Titreme hızı (Hz)",   &CRTParams::flickerSpeed, 1, 30,   1,   L"%.0f" },
    { L"Parazit",             &CRTParams::noise,        0, 1,    0,   L"%.2f" },
    { L"Yuvarlanan bant",     &CRTParams::rollBand,     0, 1,    0,   L"%.2f" },
    { L"Sinyal kayması",      &CRTParams::jitter,       0, 1,    0,   L"%.2f" },
    { L"Monokrom", nullptr, 0, 0, 0, nullptr },
    { L"Fosfor miktarı",      &CRTParams::mono,         0, 1,    0,   L"%.2f" },
};
const int kRowCount = sizeof(kRows) / sizeof(kRows[0]);
const int kSliderMax = 1000;

enum {
    ID_SLIDER = 1000, ID_VALUE = 2000, ID_RESET = 3000,
    ID_PRESET = 4000, ID_RESET_ALL, ID_Q_FAST, ID_Q_FULL, ID_FPS30, ID_FPS30_RESET,
    ID_WARP, ID_WARP_RESET, ID_TINT, ID_TINT_RESET, ID_STREAM
};

HWND g_wnd = nullptr;
HFONT g_font = nullptr, g_bold = nullptr;
int g_dpi = 96;
bool g_syncing = false;
int g_contentH = 0, g_scrollY = 0;

void ScrollTo(int y) {
    RECT rc; GetClientRect(g_wnd, &rc);
    int maxY = g_contentH - rc.bottom;
    y = y > maxY ? maxY : y;
    y = y < 0 ? 0 : y;
    if (y == g_scrollY) return;
    ScrollWindowEx(g_wnd, 0, g_scrollY - y, nullptr, nullptr, nullptr, nullptr, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
    g_scrollY = y;
    SetScrollPos(g_wnd, SB_VERT, y, TRUE);
}

// Kaydırıcıların üstünde tekerlek ayarı değiştirmesin, pencereyi kaydırsın
LRESULT CALLBACK NoWheel(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEWHEEL) return SendMessageW(GetParent(h), m, w, l);
    return DefSubclassProc(h, m, w, l);
}

int S(int v) { return MulDiv(v, g_dpi, 96); }

HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h),
                             g_wnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)(f ? f : g_font), TRUE);
    return c;
}

int ToSlider(const Row& r, double v) { return (int)std::lround((v - r.min) / (r.max - r.min) * kSliderMax); }
double FromSlider(const Row& r, int pos) {
    double v = r.min + (r.max - r.min) * pos / kSliderMax;
    if (r.step > 0) v = std::round(v / r.step) * r.step;
    return v;
}

void Sync() {
    if (!g_wnd) return;
    g_syncing = true;
    CRTParams p = GetParams();
    const CRTParams& b = BaseParams();
    for (int i = 0; i < kRowCount; i++) {
        const Row& r = kRows[i];
        if (!r.field) continue;
        double v = p.*(r.field);
        SendDlgItemMessageW(g_wnd, ID_SLIDER + i, TBM_SETPOS, TRUE, ToSlider(r, v));
        wchar_t buf[32]; swprintf(buf, 32, r.fmt, v);
        SetDlgItemTextW(g_wnd, ID_VALUE + i, buf);
        EnableWindow(GetDlgItem(g_wnd, ID_RESET + i), std::fabs(v - b.*(r.field)) > 0.0001);
    }
    CheckRadioButton(g_wnd, ID_Q_FAST, ID_Q_FULL, p.renderScale >= 2 ? ID_Q_FULL : ID_Q_FAST);
    CheckDlgButton(g_wnd, ID_FPS30, p.fps30 ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(GetDlgItem(g_wnd, ID_FPS30_RESET), p.fps30 != b.fps30);
    CheckDlgButton(g_wnd, ID_STREAM, p.stream ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(g_wnd, ID_WARP, p.warp ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(GetDlgItem(g_wnd, ID_WARP_RESET), p.warp != b.warp);
    SendDlgItemMessageW(g_wnd, ID_TINT, CB_SETCURSEL, p.tint, 0);
    EnableWindow(GetDlgItem(g_wnd, ID_TINT_RESET), p.tint != b.tint);
    g_syncing = false;
}

void Change(void (*fn)(CRTParams&, LPARAM), LPARAM arg) {
    CRTParams p = GetParams();
    fn(p, arg);
    SetParams(p);
    Sync();
}

void Build() {
    const int L = 18, W = 470;
    int y = 14;
    Make(L"STATIC", L"Hazır ayar", SS_LEFT, L, y + 4, 80, 20, -1);
    HWND combo = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 110, y, 200, 300, ID_PRESET);
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Seç…");
    for (int i = 0; i < (int)Preset::Count; i++) SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)PresetName((Preset)i));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    Make(L"BUTTON", L"Tümünü sıfırla", BS_PUSHBUTTON | WS_TABSTOP, 320, y, 130, 24, ID_RESET_ALL);
    y += 36;

    Make(L"STATIC", L"Kalite", SS_LEFT, L, y + 3, 80, 20, -1);
    Make(L"BUTTON", L"Hızlı (1x)", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 110, y, 110, 22, ID_Q_FAST);
    Make(L"BUTTON", L"Tam çözünürlük (2x)", BS_AUTORADIOBUTTON, 225, y, 180, 22, ID_Q_FULL);
    y += 28;
    Make(L"BUTTON", L"30 FPS modu (daha az güç ve ısı, hareket daha az akıcı)", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, 400, 22, ID_FPS30);
    Make(L"BUTTON", L"↺", BS_PUSHBUTTON, W - 30, y, 26, 22, ID_FPS30_RESET);
    y += 30;

    Make(L"BUTTON", L"Yayın penceresi (Discord / OBS'te filtreli görüntü için)", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, 400, 22, ID_STREAM);
    y += 30;

    for (int i = 0; i < kRowCount; i++) {
        const Row& r = kRows[i];
        if (!r.field) {
            y += 6;
            Make(L"STATIC", r.title, SS_LEFT, L, y, 300, 20, -1, g_bold);
            y += 24;
            if (r.title == kRows[0].title) {   // "Tüp" bölümünün başına bükme anahtarı
                Make(L"BUTTON", L"Görüntüyü bük (imleç de bükülerek çizilir)", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, 400, 22, ID_WARP);
                Make(L"BUTTON", L"↺", BS_PUSHBUTTON, W - 30, y, 26, 22, ID_WARP_RESET);
                y += 28;
            }
            continue;
        }
        Make(L"STATIC", r.title, SS_LEFT, L, y + 4, 150, 20, -1);
        HWND sl = Make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 170, y, 220, 26, ID_SLIDER + i);
        SendMessageW(sl, TBM_SETRANGE, TRUE, MAKELPARAM(0, kSliderMax));
        SendMessageW(sl, TBM_SETPAGESIZE, 0, 50);
        SetWindowSubclass(sl, NoWheel, 1, 0);
        Make(L"STATIC", L"", SS_RIGHT, 392, y + 4, 44, 20, ID_VALUE + i);
        Make(L"BUTTON", L"↺", BS_PUSHBUTTON, W - 30, y + 1, 26, 22, ID_RESET + i);
        y += 30;
    }
    // Monokrom rengi
    Make(L"STATIC", L"Renk", SS_LEFT, L, y + 4, 150, 20, -1);
    HWND tint = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, y, 160, 200, ID_TINT);
    SendMessageW(tint, CB_ADDSTRING, 0, (LPARAM)L"Yeşil");
    SendMessageW(tint, CB_ADDSTRING, 0, (LPARAM)L"Kehribar");
    SendMessageW(tint, CB_ADDSTRING, 0, (LPARAM)L"Beyaz");
    Make(L"BUTTON", L"↺", BS_PUSHBUTTON, W - 30, y, 26, 22, ID_TINT_RESET);
    y += 36;
    Make(L"STATIC", L"Aç/Kapat: Ctrl+Alt+Shift+C   ·   ↺ düğmesi o ayarı Standart TV değerine döndürür",
         SS_LEFT, L, y, 460, 20, -1);
    y += 30;

    g_contentH = S(y);
    g_scrollY = 0;
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONEAREST), &mi);
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VSCROLL;
    RECT rc = { 0, 0, S(W + 10) + GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi), g_contentH };
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, g_dpi);
    int width = rc.right - rc.left, height = rc.bottom - rc.top;
    int workH = mi.rcWork.bottom - mi.rcWork.top;
    if (height > workH) height = workH;
    int left = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int top = mi.rcWork.top + (workH - height) / 2;
    SetWindowPos(g_wnd, nullptr, left, top, width, height, SWP_NOZORDER);
    RECT client; GetClientRect(g_wnd, &client);
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, g_contentH - 1, (UINT)client.bottom, 0, 0 };
    SetScrollInfo(g_wnd, SB_VERT, &si, TRUE);
    Sync();
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEWHEEL:
        ScrollTo(g_scrollY - GET_WHEEL_DELTA_WPARAM(w) / 2);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        int y = g_scrollY;
        switch (LOWORD(w)) {
            case SB_LINEUP: y -= 30; break;
            case SB_LINEDOWN: y += 30; break;
            case SB_PAGEUP: y -= (int)si.nPage; break;
            case SB_PAGEDOWN: y += (int)si.nPage; break;
            case SB_THUMBTRACK: case SB_THUMBPOSITION: y = si.nTrackPos; break;
        }
        ScrollTo(y);
        return 0;
    }
    case WM_HSCROLL: {
        int id = GetDlgCtrlID((HWND)l);
        int i = id - ID_SLIDER;
        if (g_syncing || i < 0 || i >= kRowCount || !kRows[i].field) break;
        int pos = (int)SendMessageW((HWND)l, TBM_GETPOS, 0, 0);
        CRTParams p = GetParams();
        p.*(kRows[i].field) = FromSlider(kRows[i], pos);
        SetParams(p);
        // Sürüklerken kaydırıcıyı adımlara oturtmadan sadece değeri güncelle
        g_syncing = true;
        wchar_t buf[32]; swprintf(buf, 32, kRows[i].fmt, p.*(kRows[i].field));
        SetDlgItemTextW(h, ID_VALUE + i, buf);
        EnableWindow(GetDlgItem(h, ID_RESET + i), std::fabs(p.*(kRows[i].field) - BaseParams().*(kRows[i].field)) > 0.0001);
        g_syncing = false;
        return 0;
    }
    case WM_COMMAND: {
        if (g_syncing) break;
        int id = LOWORD(w), code = HIWORD(w);
        const CRTParams& b = BaseParams();
        if (id >= ID_RESET && id < ID_RESET + kRowCount) {
            int i = id - ID_RESET;
            CRTParams p = GetParams(); p.*(kRows[i].field) = b.*(kRows[i].field); SetParams(p); Sync();
        } else if (id == ID_PRESET && code == CBN_SELCHANGE) {
            int sel = (int)SendDlgItemMessageW(h, ID_PRESET, CB_GETCURSEL, 0, 0);
            if (sel > 0) {
                CRTParams cur = GetParams();
                CRTParams p = PresetParams((Preset)(sel - 1));
                p.renderScale = cur.renderScale; p.fps30 = cur.fps30; p.stream = cur.stream; p.capturable = cur.capturable;
                SetParams(p); Sync();
                SendDlgItemMessageW(h, ID_PRESET, CB_SETCURSEL, 0, 0);
            }
        } else if (id == ID_RESET_ALL) {
            CRTParams cur = GetParams();
            CRTParams p = BaseParams(); p.renderScale = cur.renderScale; p.fps30 = cur.fps30; p.stream = cur.stream; p.capturable = cur.capturable; p.stream = cur.stream;
            SetParams(p); Sync();
        } else if (id == ID_Q_FAST || id == ID_Q_FULL) {
            Change([](CRTParams& p, LPARAM a) { p.renderScale = a ? 2.0 : 1.0; }, id == ID_Q_FULL);
        } else if (id == ID_FPS30) {
            Change([](CRTParams& p, LPARAM a) { p.fps30 = a != 0; }, IsDlgButtonChecked(h, ID_FPS30) == BST_CHECKED);
        } else if (id == ID_FPS30_RESET) {
            Change([](CRTParams& p, LPARAM) { p.fps30 = BaseParams().fps30; }, 0);
        } else if (id == ID_STREAM) {
            Change([](CRTParams& p, LPARAM a) { p.stream = a != 0; }, IsDlgButtonChecked(h, ID_STREAM) == BST_CHECKED);
        } else if (id == ID_WARP) {
            Change([](CRTParams& p, LPARAM a) { p.warp = a != 0; }, IsDlgButtonChecked(h, ID_WARP) == BST_CHECKED);
        } else if (id == ID_WARP_RESET) {
            Change([](CRTParams& p, LPARAM) { p.warp = BaseParams().warp; }, 0);
        } else if (id == ID_TINT && code == CBN_SELCHANGE) {
            Change([](CRTParams& p, LPARAM a) { p.tint = (int)a; }, SendDlgItemMessageW(h, ID_TINT, CB_GETCURSEL, 0, 0));
        } else if (id == ID_TINT_RESET) {
            Change([](CRTParams& p, LPARAM) { p.tint = BaseParams().tint; }, 0);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)w, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_wnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

void ShowSettingsWindow(HINSTANCE inst) {
    if (g_wnd) { ShowWindow(g_wnd, SW_SHOWNORMAL); SetForegroundWindow(g_wnd); return; }
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.lpszClassName = L"CRTSettingsWindow";
        RegisterClassW(&wc);
        registered = true;
    }
    g_wnd = CreateWindowExW(0, L"CRTSettingsWindow", L"CRT Ayarları", WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VSCROLL,
                            CW_USEDEFAULT, CW_USEDEFAULT, 500, 900, nullptr, nullptr, inst, nullptr);
    g_dpi = GetDpiForWindow(g_wnd);
    if (g_font) DeleteObject(g_font);
    if (g_bold) DeleteObject(g_bold);
    g_font = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_bold = CreateFontW(-S(13), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    Build();
    ShowWindow(g_wnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_wnd);
}

void RefreshSettingsWindow() { Sync(); }

bool IsSettingsDialogMessage(MSG* msg) {
    return g_wnd && IsDialogMessageW(g_wnd, msg);
}
