#include "overlay.h"
#include "app.h"
#include <d3dcompiler.h>
#include <cmath>
#include <algorithm>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

const wchar_t* Overlay::kClassName = L"CRTOverlayWindow";
const wchar_t* Overlay::kStreamClassName = L"CRTStreamWindow";

Overlay::Overlay(ComPtr<IDXGIAdapter1> adapter, ComPtr<IDXGIOutput1> output, HMONITOR monitor, RECT bounds)
    : adapter_(adapter), output_(output), monitor_(monitor), bounds_(bounds) {
    width_ = bounds.right - bounds.left;
    height_ = bounds.bottom - bounds.top;
    DXGI_OUTPUT_DESC od;
    if (SUCCEEDED(output->GetDesc(&od))) rotation_ = (float)od.Rotation;
}

Overlay::~Overlay() { Stop(); }

bool Overlay::Start(HINSTANCE inst, HWND notify, bool stream, std::wstring& error) {
    notify_ = notify;
    // Tıklamaları geçiren (LAYERED+TRANSPARENT), her zaman üstte, görev çubuğunda/Alt+Tab'da görünmeyen
    // (TOOLWINDOW, tüm sanal masaüstlerinde görünür), odak almayan pencere. İçeriği DirectComposition'dan gelir.
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT |
               WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(ex, kClassName, L"CRT", WS_POPUP,
                            bounds_.left, bounds_.top, width_, height_,
                            nullptr, nullptr, inst, nullptr);
    if (!hwnd_) { error = L"Kaplama penceresi oluşturulamadı"; return false; }
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);

    // Kendi penceremiz yakalamaya girmesin (yoksa filtre kendi çıktısını tekrar işler)
    MONITORINFO mi = { sizeof(mi) };
    magMode_ = GetParams().capturable && GetMonitorInfoW(monitor_, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
    if (!magMode_ && !SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        error = L"Bu Windows sürümü pencereyi ekran yakalamadan hariç tutmayı desteklemiyor.\n"
                L"Windows 10 sürüm 2004 (Mayıs 2020) veya daha yenisi gerekli.";
        DestroyWindow(hwnd_); hwnd_ = nullptr;
        return false;
    }

    UINT dpi = GetDpiForWindow(hwnd_);
    dpiScale_ = dpi > 0 ? dpi / 96.0f : 1.0f;

    // "Hızlı" kalite: yüksek DPI ekranlarda yarım çözünürlükte çiz (macOS'taki 1x ile aynı mantık).
    // 100-150% ekranlarda zaten tam çözünürlük gerekir, yoksa tarama çizgileri piksel altına düşer.
    CRTParams p = GetParams();
    int div = (p.renderScale >= 2.0) ? 1 : std::max(1, (int)std::floor(dpiScale_));
    renderW_ = width_ / div;
    renderH_ = height_ / div;
    renderScale_ = std::max(1.0f, dpiScale_ / div);

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    KeepOnTop();

    if (stream && !InitStreamWindow(inst)) Log(L"yayın penceresi oluşturulamadı");

    startTime_ = NowSeconds();
    running_ = true;
    thread_ = std::thread([this] { RenderThread(); });
    Log(L"overlay: %dx%d çizim %dx%d dpi=%.2f ölçek=%.2f", width_, height_, renderW_, renderH_, dpiScale_, renderScale_);
    return true;
}

void Overlay::Stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
    streamSwap_.Reset();
    if (streamWnd_) { DestroyWindow(streamWnd_); streamWnd_ = nullptr; }
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
}

// Kaplama ekran yakalamadan hariç olduğu için Discord/OBS onu göremez. Yayın için filtrelenmiş
// görüntünün kopyasını ayrı, normal bir pencereye de çiziyoruz. Pencere ekranların DIŞINDA durur:
// böylece kendi yakalamamıza girmez (geri besleme olmaz) ama "pencere paylaş" listesinde görünür.
bool Overlay::InitStreamWindow(HINSTANCE inst) {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 200;
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    streamWnd_ = CreateWindowExW(WS_EX_APPWINDOW, kStreamClassName, L"CRT TV Filter - Yayın", WS_POPUP,
                                 x, y, renderW_, renderH_, nullptr, nullptr, inst, nullptr);
    if (!streamWnd_) return false;
    ShowWindow(streamWnd_, SW_SHOWNOACTIVATE);
    return true;
}

// Yakalama koptuğunda (tam ekran oyun vb.) donmuş son kare ekranı kaplamasın
void Overlay::ShowContent(bool show) {
    if (show == contentShown_ || !dcompTarget_) return;
    contentShown_ = show;
    dcompTarget_->SetRoot(show ? dcompVisual_.Get() : nullptr);
    dcomp_->Commit();
}

void Overlay::KeepOnTop() {
    if (hwnd_)
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
}

// ---------------------------------------------------------------------------------------------
bool Overlay::InitDevice(std::wstring& error) {
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL got;
    // Desktop Duplication, cihazın yakalanan monitörün bağlı olduğu ekran kartında olmasını ister
    HRESULT hr = D3D11CreateDevice(adapter_.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &dev_, &got, &ctx_);
    if (FAILED(hr)) { error = L"Direct3D 11 cihazı oluşturulamadı"; return false; }
    return true;
}

bool Overlay::InitSwapChain(std::wstring& error) {
    ComPtr<IDXGIDevice> dxgiDev;
    dev_.As(&dxgiDev);
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGIAdapter> fadapter;
    if (!dxgiDev || FAILED(dxgiDev->GetAdapter(&fadapter)) || FAILED(fadapter->GetParent(IID_PPV_ARGS(&factory)))) { error = L"DXGI fabrikası oluşturulamadı"; return false; }

    DXGI_SWAP_CHAIN_DESC1 d = {};
    d.Width = renderW_;
    d.Height = renderH_;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;    // çıktımız her yerde opak
    if (FAILED(factory->CreateSwapChainForComposition(dev_.Get(), &d, nullptr, &swap_))) {
        error = L"Swap chain oluşturulamadı"; return false;
    }

    if (FAILED(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&dcomp_)))) { error = L"DirectComposition başlatılamadı"; return false; }
    if (FAILED(dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_))) { error = L"DirectComposition hedefi oluşturulamadı"; return false; }
    dcomp_->CreateVisual(&dcompVisual_);
    dcompVisual_->SetContent(swap_.Get());
    if (renderW_ != width_ || renderH_ != height_) {
        // Yarım çözünürlükte çizilen görüntüyü ekran boyutuna büyüt
        ComPtr<IDCompositionScaleTransform> st;
        dcomp_->CreateScaleTransform(&st);
        st->SetScaleX((float)width_ / renderW_);
        st->SetScaleY((float)height_ / renderH_);
        dcompVisual_->SetTransform(st.Get());
    }
    dcomp_->Commit();

    if (streamWnd_) {
        DXGI_SWAP_CHAIN_DESC1 sd = d;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.Scaling = DXGI_SCALING_STRETCH;
        if (FAILED(factory->CreateSwapChainForHwnd(dev_.Get(), streamWnd_, &sd, nullptr, nullptr, &streamSwap_)))
            Log(L"yayın swap chain oluşturulamadı");
        else
            factory->MakeWindowAssociation(streamWnd_, DXGI_MWA_NO_ALT_ENTER);
    }

    ComPtr<ID3D11Texture2D> back;
    swap_->GetBuffer(0, IID_PPV_ARGS(&back));
    dev_->CreateRenderTargetView(back.Get(), nullptr, &rtv_);
    return true;
}

bool Overlay::InitDuplication() {
    dupl_.Reset();
    HRESULT hr = output_->DuplicateOutput(dev_.Get(), &dupl_);
    if (FAILED(hr)) {
        // E_ACCESSDENIED: UAC / kilit ekranı gibi güvenli masaüstü; biraz sonra tekrar denenir
        static int logged = 0;
        if (logged++ < 5) Log(L"yakalama başlatılamadı hr=0x%08X (tekrar denenecek)", (unsigned)hr);
        return false;
    }
    Log(L"yakalama başladı");
    return true;
}

bool Overlay::InitPipeline(std::wstring& error) {
    ComPtr<ID3DBlob> vsb, psb, err;
    size_t len = strlen(kCRTShaderSource);
    if (FAILED(D3DCompile(kCRTShaderSource, len, "crt", nullptr, nullptr, "vmain", "vs_4_0", 0, 0, &vsb, &err)) ||
        FAILED(D3DCompile(kCRTShaderSource, len, "crt", nullptr, nullptr, "fmain", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psb, &err))) {
        std::string msg = err ? std::string((const char*)err->GetBufferPointer(), err->GetBufferSize()) : "?";
        error = L"Shader derlenemedi: " + std::wstring(msg.begin(), msg.end());
        return false;
    }
    dev_->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_);
    dev_->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_);

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = sizeof(Uniforms);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    dev_->CreateBuffer(&bd, nullptr, &cbuf_);

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    dev_->CreateSamplerState(&sd, &sampler_);

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    dev_->CreateRasterizerState(&rd, &raster_);

    // İmleç yokken bağlanacak 1x1 şeffaf doku
    uint32_t zero = 0;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = 1; td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = { &zero, 4, 4 };
    ComPtr<ID3D11Texture2D> empty;
    dev_->CreateTexture2D(&td, &init, &empty);
    dev_->CreateShaderResourceView(empty.Get(), nullptr, &emptySRV_);
    return true;
}

bool Overlay::UpdateCursorTexture() {
    auto img = CurrentCursorImage();
    if (!img || img->width == 0) return false;
    if (img->id == cursorImageId_ && cursorSRV_) return true;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = img->width; td.Height = img->height; td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = { img->bgra.data(), (UINT)img->width * 4, 0 };
    cursorTex_.Reset(); cursorSRV_.Reset();
    if (FAILED(dev_->CreateTexture2D(&td, &init, &cursorTex_))) return false;
    dev_->CreateShaderResourceView(cursorTex_.Get(), nullptr, &cursorSRV_);
    cursorImageId_ = img->id;
    cursorW_ = img->width; cursorH_ = img->height;
    cursorHotX_ = img->hotX; cursorHotY_ = img->hotY;
    return true;
}

// ---------------------------------------------------------------------------------------------
bool Overlay::PresentFrame(bool fps30) {
    RenderFrame(true);
    if (streamSwap_) {
        ComPtr<ID3D11Texture2D> from, to;
        swap_->GetBuffer(0, IID_PPV_ARGS(&from));
        streamSwap_->GetBuffer(0, IID_PPV_ARGS(&to));
        if (from && to) ctx_->CopyResource(to.Get(), from.Get());
        streamSwap_->Present(0, 0);
    }
    HRESULT pr = swap_->Present(1, 0);
    if (pr == DXGI_ERROR_DEVICE_REMOVED || pr == DXGI_ERROR_DEVICE_RESET) {
        Log(L"ekran kartı sıfırlandı hr=0x%08X", (unsigned)pr);
        PostMessageW(notify_, WM_CRT_REBUILD, 0, 0);
        return false;
    }
    ShowContent(true);
    healthy_ = true;
    return true;
}

bool Overlay::UploadFrame(int w, int h) {
    if (frame_) {
        D3D11_TEXTURE2D_DESC cur;
        frame_->GetDesc(&cur);
        if ((int)cur.Width != w || (int)cur.Height != h) { frame_.Reset(); frameSRV_.Reset(); }
    }
    if (!frame_) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = w; td.Height = h; td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev_->CreateTexture2D(&td, nullptr, &frame_))) return false;
        dev_->CreateShaderResourceView(frame_.Get(), nullptr, &frameSRV_);
    }
    ctx_->UpdateSubresource(frame_.Get(), 0, nullptr, magPixels_.data(), w * 4, 0);
    return true;
}

void Overlay::MagLoop() {
    auto mag = std::make_unique<MagCapture>();
    bool ready = mag->Init(hwnd_, bounds_);
    bool calibrated = false, swapRB = false, flipY = false;
    double lostSince = 0, fpsStart = NowSeconds();
    int frames = 0, w = 0, h = 0;
    rotation_ = 1.0f;   // büyüteç görüntüsü ekranda göründüğü yönde gelir

    while (ready && running_) {
        CRTParams p = GetParams();
        double now = NowSeconds();
        double minGap = (p.fps30 ? 1.0 / 30 : 1.0 / 60) - 0.0025;
        if (now - lastRender_ < minGap) { Sleep(1); continue; }
        lastRender_ = now;

        bool got = mag->Grab(magPixels_, w, h);
        if (got && !calibrated) {
            // Filtre henüz görünmüyor: referans görüntü temiz
            got = calibrated = CalibrateMagFrame(magPixels_, w, h, bounds_, swapRB, flipY);
        }
        if (!got) {
            if (lostSince == 0) lostSince = now;
            if (now - lostSince > 1.5) {
                if (!calibrated) break;          // hiç çalışmadı: DXGI'ye dön
                ShowContent(false);              // UAC / kilit ekranı: donmuş kare kalmasın
                healthy_ = false;
            }
            Sleep(20);
            continue;
        }
        lostSince = 0;
        FixMagFrame(magPixels_, w, h, swapRB, flipY);
        if (!UploadFrame(w, h) || !PresentFrame(p.fps30)) return;
        if (++frames, now - fpsStart >= 10) {
            Log(L"fps=%.1f (büyüteç)", frames / (now - fpsStart));
            frames = 0; fpsStart = now;
        }
    }
    if (running_) {
        Log(L"büyüteç yakalaması çalışmadı; DXGI kullanılacak (ekran paylaşımında görünmez)");
        ShowContent(false);
        SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE);
        frame_.Reset(); frameSRV_.Reset();
        DXGI_OUTPUT_DESC od;
        if (SUCCEEDED(output_->GetDesc(&od))) rotation_ = (float)od.Rotation;
        magMode_ = false;
    }
}

void Overlay::RenderThread() {
    std::wstring err;
    if (!InitDevice(err) || !InitSwapChain(err) || !InitPipeline(err)) {
        Log(L"overlay başlatılamadı: %s", err.c_str());
        PostMessageW(notify_, WM_CRT_FAILED, 0, (LPARAM)new std::wstring(err));
        return;
    }
    // Çizim thread'ine yüksek öncelik: geçişlerde ve yük altında takılmasın
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    double lastDuplTry = 0, lostSince = 0;
    int frames = 0;
    double fpsStart = NowSeconds();
    bool dirty = false;

    if (magMode_) {
        MagLoop();
        if (magMode_) return;   // durduruldu veya yeniden kurulacak
    }

    while (running_) {
        if (!dupl_) {
            double now = NowSeconds();
            if (lostSince == 0) lostSince = now;
            if (now - lastDuplTry > 0.5) { lastDuplTry = now; InitDuplication(); }
            if (!dupl_) {
                if (now - lostSince > 1.0) { ShowContent(false); healthy_ = false; frame_.Reset(); frameSRV_.Reset(); }
                if (FAILED(dev_->GetDeviceRemovedReason())) { PostMessageW(notify_, WM_CRT_REBUILD, 0, 0); return; }
                Sleep(50);
                continue;
            }
        }
        lostSince = 0;

        // Yeni kare var mı? (beklemeden sor)
        DXGI_OUTDUPL_FRAME_INFO info = {};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl_->AcquireNextFrame(0, &info, &res);
        if (hr == S_OK) {
            // LastPresentTime 0 = sadece fare oynadı. Elimizde hiç kare yoksa yine de al.
            if (info.LastPresentTime.QuadPart != 0 || !frame_) {
                ComPtr<ID3D11Texture2D> src;
                if (SUCCEEDED(res.As(&src))) {
                    D3D11_TEXTURE2D_DESC sd;
                    src->GetDesc(&sd);
                    if (frame_) {   // çözünürlük/format değiştiyse dokuyu yeniden oluştur
                        D3D11_TEXTURE2D_DESC cur;
                        frame_->GetDesc(&cur);
                        if (cur.Width != sd.Width || cur.Height != sd.Height || cur.Format != sd.Format) { frame_.Reset(); frameSRV_.Reset(); }
                    }
                    if (!frame_) {
                        D3D11_TEXTURE2D_DESC fd = sd;
                        fd.Usage = D3D11_USAGE_DEFAULT;
                        fd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                        fd.CPUAccessFlags = 0;
                        fd.MiscFlags = 0;
                        fd.MipLevels = 1; fd.ArraySize = 1;
                        if (SUCCEEDED(dev_->CreateTexture2D(&fd, nullptr, &frame_)))
                            dev_->CreateShaderResourceView(frame_.Get(), nullptr, &frameSRV_);
                    }
                    if (frame_) { ctx_->CopyResource(frame_.Get(), src.Get()); dirty = true; }
                }
            }
            dupl_->ReleaseFrame();
        } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
            // Çözünürlük değişimi, UAC, tam ekran oyun geçişi vb.: yakalamayı yeniden kur
            Log(L"yakalama kesildi hr=0x%08X, yeniden kuruluyor", (unsigned)hr);
            dupl_.Reset();
            continue;
        }

        if (!frame_) { Sleep(5); continue; }    // ilk kare gelmeden hiçbir şey gösterme

        // Gerektiği kadar çiz (macOS sürümüyle aynı politika)
        uint64_t ver = 0;
        CRTParams p = GetParams(&ver);
        bool animated = p.flicker > 0.001 || p.noise > 0.001 || p.rollBand > 0.001 || p.jitter > 0.001;
        POINT cp{}; GetCursorPos(&cp);
        HCURSOR ch = SoftwareCursorActive() ? CurrentCursorHandle() : nullptr;
        // Fare durduğu halde şekli değişebilir (link üstünde el, metin üstünde I-beam): onu da yakala
        bool cursorMoved = SoftwareCursorActive() && (cp.x != lastCursor_.x || cp.y != lastCursor_.y || ch != lastCursorHandle_);
        bool paramsChanged = ver != lastParamsVersion_;
        double now = NowSeconds();
        if (!dirty && !animated && !cursorMoved && !paramsChanged && now - lastRender_ < 1.0) {
            Sleep(p.fps30 ? 15 : 4);
            continue;
        }
        // Kare hızını süreyle sınırla: 120/144/240 Hz ekranlarda vsync tek başına GPU'yu boşa yorar
        double minGap = (p.fps30 ? 1.0 / 30 : 1.0 / 60) - 0.0025;
        if (now - lastRender_ < minGap) { Sleep(1); continue; }
        lastCursor_ = cp;
        lastCursorHandle_ = ch;
        lastParamsVersion_ = ver;
        lastRender_ = now;
        dirty = false;

        if (!PresentFrame(p.fps30)) return;

        if (++frames, now - fpsStart >= 10) {
            Log(L"fps=%.1f", frames / (now - fpsStart));
            frames = 0; fpsStart = now;
        }
    }
}

void Overlay::RenderFrame(bool) {
    CRTParams p = GetParams();
    Uniforms u;
    u.resX = (float)renderW_;
    u.resY = (float)renderH_;
    u.time = (float)(NowSeconds() - startTime_);
    u.scale = renderScale_;
    u.curvature = (float)p.curvature;
    u.scanline = (float)p.scanline;
    u.mask = (float)p.mask;
    u.pixelSize = (float)p.pixelSize * renderScale_;
    u.flicker = (float)p.flicker;
    u.flickerSpeed = (float)p.flickerSpeed;
    u.warp = p.warp ? 1.0f : 0.0f;
    u.vignette = (float)p.vignette;
    u.chroma = (float)p.chroma;
    u.bloom = (float)p.bloom;
    u.noise = (float)p.noise;
    u.brightness = (float)p.brightness;
    u.saturation = (float)p.saturation;
    u.rollBand = (float)p.rollBand;
    u.cornerRadius = (float)p.cornerRadius;
    u.mono = (float)p.mono;
    float tint[3]; TintRGB(p.tint, tint);
    u.tintR = tint[0]; u.tintG = tint[1]; u.tintB = tint[2];
    u.jitter = (float)p.jitter;
    u.srcW = 1.0f; u.srcH = 1.0f;
    u.rotation = rotation_;

    // Yazılım imleci: içerik koordinatında, bükülmeyle birlikte çizilir
    ID3D11ShaderResourceView* curSRV = emptySRV_.Get();
    if (SoftwareCursorActive()) {
        POINT cp{}; GetCursorPos(&cp);
        if (cp.x >= bounds_.left && cp.x < bounds_.right && cp.y >= bounds_.top && cp.y < bounds_.bottom &&
            UpdateCursorTexture()) {
            curSRV = cursorSRV_.Get();
            u.curOn = 1.0f;
            u.curX = (float)(cp.x - bounds_.left - cursorHotX_) / width_;
            u.curY = (float)(cp.y - bounds_.top - cursorHotY_) / height_;
            u.curW = (float)cursorW_ / width_;
            u.curH = (float)cursorH_ / height_;
        }
    }

    ctx_->UpdateSubresource(cbuf_.Get(), 0, nullptr, &u, 0, 0);
    D3D11_VIEWPORT vp = { 0, 0, (float)renderW_, (float)renderH_, 0, 1 };
    ctx_->RSSetViewports(1, &vp);
    ctx_->RSSetState(raster_.Get());
    ID3D11RenderTargetView* rtv = rtv_.Get();
    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx_->IASetInputLayout(nullptr);
    ctx_->VSSetShader(vs_.Get(), nullptr, 0);
    ctx_->PSSetShader(ps_.Get(), nullptr, 0);
    ID3D11Buffer* cb = cbuf_.Get();
    ctx_->PSSetConstantBuffers(0, 1, &cb);
    ID3D11ShaderResourceView* srvs[2] = { frameSRV_.Get(), curSRV };
    ctx_->PSSetShaderResources(0, 2, srvs);
    ID3D11SamplerState* s = sampler_.Get();
    ctx_->PSSetSamplers(0, 1, &s);
    ctx_->Draw(4, 0);
}
