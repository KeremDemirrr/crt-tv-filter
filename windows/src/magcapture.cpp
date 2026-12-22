#include "magcapture.h"
#include "app.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
// magnification.h her derleyicide yok: gereken tanımlar
struct MagImageHeader { UINT width, height; GUID format; UINT stride, offset; SIZE_T cbSize; };
typedef BOOL (CALLBACK* ScalingCallback)(HWND, void*, MagImageHeader, void*, MagImageHeader, RECT, RECT, HRGN);
typedef BOOL (WINAPI* InitFn)();
typedef BOOL (WINAPI* SetSourceFn)(HWND, RECT);
typedef BOOL (WINAPI* SetFilterFn)(HWND, DWORD, int, HWND*);
typedef BOOL (WINAPI* SetCallbackFn)(HWND, ScalingCallback);

struct Target { std::vector<uint32_t>* out; int w, h; bool got; };
thread_local Target* t_target = nullptr;
thread_local SetSourceFn t_setSource = nullptr;
thread_local InitFn t_uninit = nullptr;

BOOL CALLBACK OnImage(HWND, void* src, MagImageHeader hdr, void*, MagImageHeader, RECT, RECT, HRGN) {
    Target* t = t_target;
    if (!t || !src || hdr.width == 0 || hdr.height == 0 || hdr.stride < hdr.width * 4) return FALSE;
    t->w = (int)hdr.width; t->h = (int)hdr.height;
    t->out->resize((size_t)t->w * t->h);
    const uint8_t* p = (const uint8_t*)src + hdr.offset;
    for (int y = 0; y < t->h; y++)
        memcpy(t->out->data() + (size_t)y * t->w, p + (size_t)y * hdr.stride, (size_t)t->w * 4);
    t->got = true;
    return TRUE;
}

void Pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
}
}

MagCapture::~MagCapture() {
    if (host_) DestroyWindow(host_);   // büyüteç alt penceresi de gider
    if (dll_) { if (t_uninit) t_uninit(); FreeLibrary(dll_); }
}

bool MagCapture::Init(HWND exclude, RECT source) {
    source_ = source;
    dll_ = LoadLibraryW(L"Magnification.dll");
    if (!dll_) return false;
    auto init = (InitFn)GetProcAddress(dll_, "MagInitialize");
    t_uninit = (InitFn)GetProcAddress(dll_, "MagUninitialize");
    t_setSource = (SetSourceFn)GetProcAddress(dll_, "MagSetWindowSource");
    auto setFilter = (SetFilterFn)GetProcAddress(dll_, "MagSetWindowFilterList");
    auto setCallback = (SetCallbackFn)GetProcAddress(dll_, "MagSetImageScalingCallback");
    if (!init || !t_setSource || !setFilter || !setCallback || !init()) return false;

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = inst;
    wc.lpszClassName = L"CRTMagHost";
    RegisterClassW(&wc);   // ikinci kez çağrılırsa zaten kayıtlıdır

    int w = source.right - source.left, h = source.bottom - source.top;
    host_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"CRTMagHost", L"", WS_POPUP, 0, 0, w, h, nullptr, nullptr, inst, nullptr);
    if (!host_) return false;
    mag_ = CreateWindowW(L"Magnifier", L"", WS_CHILD | WS_VISIBLE, 0, 0, w, h, host_, nullptr, inst, nullptr);
    if (!mag_) return false;
    ShowWindow(host_, SW_HIDE);
    if (!setCallback(mag_, OnImage)) return false;
    HWND list[1] = { exclude };
    return setFilter(mag_, 0 /* MW_FILTERMODE_EXCLUDE */, 1, list) != FALSE;
}

bool MagCapture::Grab(std::vector<uint32_t>& out, int& width, int& height) {
    if (!mag_) return false;
    Pump();
    Target t = { &out, 0, 0, false };
    t_target = &t;
    BOOL ok = t_setSource(mag_, source_);   // geri çağrı bu çağrının içinde gelir
    t_target = nullptr;
    if (!ok || !t.got) return false;
    width = t.w; height = t.h;
    return true;
}

// ---------------------------------------------------------------------------------------------
static bool GdiGrab(RECT r, int w, int h, std::vector<uint32_t>& out) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        ok = BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY) != FALSE;
        if (ok) { out.resize((size_t)w * h); memcpy(out.data(), bits, out.size() * 4); }
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

bool CalibrateMagFrame(const std::vector<uint32_t>& f, int w, int h, RECT source, bool& swapRB, bool& flipY) {
    swapRB = false; flipY = false;
    std::vector<uint32_t> ref;
    if (!GdiGrab(source, w, h, ref)) return true;   // karşılaştıramıyoruz: veriyi olduğu gibi kullan
    long long err[4] = {};
    int samples = 0;
    bool magNonBlack = false, refNonBlack = false;
    for (int y = 3; y < h; y += 17)
        for (int x = 5; x < w; x += 23) {
            uint32_t r = ref[(size_t)y * w + x];
            if (r & 0xFFFFFF) refNonBlack = true;
            for (int v = 0; v < 4; v++) {
                uint32_t m = f[(size_t)((v & 2) ? h - 1 - y : y) * w + x];
                if (m & 0xFFFFFF) magNonBlack = true;
                if (v & 1) m = (m & 0xFF00FF00) | ((m >> 16) & 0xFF) | ((m & 0xFF) << 16);
                for (int c = 0; c < 24; c += 8) err[v] += std::abs((int)((m >> c) & 0xFF) - (int)((r >> c) & 0xFF));
            }
            samples++;
        }
    if (refNonBlack && !magNonBlack) return false;
    int best = (int)(std::min_element(err, err + 4) - err);
    swapRB = best & 1; flipY = (best & 2) != 0;
    Log(L"büyüteç kalibrasyonu: RB=%d dikey=%d hata=%lld/%d", swapRB, flipY, err[best], samples * 3);
    return true;
}

void FixMagFrame(std::vector<uint32_t>& f, int w, int h, bool swapRB, bool flipY) {
    if (swapRB)
        for (uint32_t& m : f) m = (m & 0xFF00FF00) | ((m >> 16) & 0xFF) | ((m & 0xFF) << 16);
    if (flipY)
        for (int y = 0; y < h / 2; y++)
            std::swap_ranges(f.begin() + (size_t)y * w, f.begin() + (size_t)(y + 1) * w, f.begin() + (size_t)(h - 1 - y) * w);
}
