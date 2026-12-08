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

Overlay::Overlay(ComPtr<IDXGIAdapter1> adapter, ComPtr<IDXGIOutput1> output, HMONITOR monitor, RECT bounds)
    : adapter_(adapter), output_(output), monitor_(monitor), bounds_(bounds) {
    width_ = bounds.right - bounds.left;
    height_ = bounds.bottom - bounds.top;
}

Overlay::~Overlay() { Stop(); }

bool Overlay::Start(HINSTANCE inst, std::wstring& error) {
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
    if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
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

    startTime_ = NowSeconds();
    running_ = true;
    thread_ = std::thread([this] { RenderThread(); });
    Log(L"overlay: %dx%d çizim %dx%d dpi=%.2f ölçek=%.2f", width_, height_, renderW_, renderH_, dpiScale_, renderScale_);
    return true;
}

void Overlay::Stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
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
    dcompTarget_->SetRoot(dcompVisual_.Get());
    dcomp_->Commit();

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
void Overlay::RenderThread() {
    std::wstring err;
    if (!InitDevice(err) || !InitSwapChain(err) || !InitPipeline(err)) {
        Log(L"overlay başlatılamadı: %s", err.c_str());
        threadError_ = err;
        return;
    }
    // Çizim thread'ine yüksek öncelik: geçişlerde ve yük altında takılmasın
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    double lastDuplTry = 0;
    int frames = 0;
    double fpsStart = NowSeconds();

    while (running_) {
        if (!dupl_) {
            double now = NowSeconds();
            if (now - lastDuplTry > 0.5) { lastDuplTry = now; InitDuplication(); }
            if (!dupl_) { Sleep(50); continue; }
        }

        // Yeni kare var mı? (beklemeden sor)
        bool newFrame = false;
        DXGI_OUTDUPL_FRAME_INFO info = {};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl_->AcquireNextFrame(0, &info, &res);
        if (hr == S_OK) {
            if (info.LastPresentTime.QuadPart != 0) {     // sadece fare hareket ettiyse görüntü değişmemiştir
                ComPtr<ID3D11Texture2D> src;
                res.As(&src);
                D3D11_TEXTURE2D_DESC sd;
                src->GetDesc(&sd);
                if (!frame_) {
                    D3D11_TEXTURE2D_DESC fd = sd;
                    fd.Usage = D3D11_USAGE_DEFAULT;
                    fd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    fd.CPUAccessFlags = 0;
                    fd.MiscFlags = 0;
                    fd.MipLevels = 1; fd.ArraySize = 1;
                    dev_->CreateTexture2D(&fd, nullptr, &frame_);
                    dev_->CreateShaderResourceView(frame_.Get(), nullptr, &frameSRV_);
                }
                ctx_->CopyResource(frame_.Get(), src.Get());
                newFrame = true;
            }
            dupl_->ReleaseFrame();
        } else if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            // Çözünürlük değişimi, UAC, tam ekran oyun geçişi vb.: yakalamayı yeniden kur
            Log(L"yakalama kesildi hr=0x%08X, yeniden kuruluyor", (unsigned)hr);
            dupl_.Reset();
            continue;
        } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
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
        if (!newFrame && !animated && !cursorMoved && !paramsChanged && now - lastRender_ < 1.0) {
            Sleep(p.fps30 ? 33 : 8);
            continue;
        }
        lastCursor_ = cp;
        lastCursorHandle_ = ch;
        lastParamsVersion_ = ver;
        lastRender_ = now;

        RenderFrame(newFrame);
        // Dikey senkronla sun: 60 Hz ekranda 1 = 60 FPS, 2 = 30 FPS
        swap_->Present(p.fps30 ? 2 : 1, 0);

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
