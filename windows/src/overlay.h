// Monitör başına bir kaplama penceresi: ekranı yakalar (DXGI Desktop Duplication),
// CRT shader'ından geçirir ve tıklamaları alttaki uygulamalara geçiren pencerede gösterir.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <atomic>
#include <thread>
#include <string>
#include "params.h"
#include "shader.h"
#include "magcapture.h"
#include <vector>
#include <memory>

using Microsoft::WRL::ComPtr;

class Overlay {
public:
    Overlay(ComPtr<IDXGIAdapter1> adapter, ComPtr<IDXGIOutput1> output, HMONITOR monitor, RECT bounds);
    ~Overlay();

    /// Pencereyi oluşturur (ana thread'de çağrılmalı) ve çizim thread'ini başlatır
    bool Start(HINSTANCE inst, HWND notify, bool stream, std::wstring& error);
    void Stop();
    /// Görev çubuğu vb. başka "her zaman üstte" pencerelerin üstünde kal
    void KeepOnTop();
    /// Yakalama çalışıyor mu (çalışmıyorsa imleci gizli bırakmamalıyız)
    bool Healthy() const { return healthy_; }
    HWND Window() const { return hwnd_; }
    RECT Bounds() const { return bounds_; }

    static const wchar_t* kClassName;
    static const wchar_t* kStreamClassName;

private:
    void RenderThread();
    bool InitDevice(std::wstring& error);
    bool InitSwapChain(std::wstring& error);
    bool InitDuplication();
    bool InitPipeline(std::wstring& error);
    bool InitStreamWindow(HINSTANCE inst);
    void ShowContent(bool show);
    bool UpdateCursorTexture();
    void RenderFrame(bool newFrame);
    void MagLoop();               // büyüteç yakalaması; dönerse DXGI yoluna geçilir
    bool UploadFrame(int w, int h);
    bool PresentFrame(bool fps30);

    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<IDXGIOutput1> output_;
    HMONITOR monitor_;
    RECT bounds_;                 // fiziksel piksel, sanal masaüstü koordinatı
    int width_ = 0, height_ = 0;  // monitörün fiziksel boyutu
    int renderW_ = 0, renderH_ = 0;
    float renderScale_ = 1.0f;    // çizim pikseli / DIP (macOS'taki "scale" karşılığı)
    float dpiScale_ = 1.0f;
    HWND hwnd_ = nullptr;

    // D3D
    ComPtr<ID3D11Device> dev_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> dcompVisual_;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11Texture2D> frame_;          // son yakalanan kare (kopya)
    ComPtr<ID3D11ShaderResourceView> frameSRV_;
    ComPtr<ID3D11Texture2D> cursorTex_;
    ComPtr<ID3D11ShaderResourceView> cursorSRV_;
    ComPtr<ID3D11ShaderResourceView> emptySRV_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11Buffer> cbuf_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11RasterizerState> raster_;
    uint64_t cursorImageId_ = 0;
    int cursorW_ = 0, cursorH_ = 0, cursorHotX_ = 0, cursorHotY_ = 0;

    std::thread thread_;
    std::atomic<bool> running_{false};
    double startTime_ = 0;
    uint64_t lastParamsVersion_ = 0;
    POINT lastCursor_{-1, -1};
    HCURSOR lastCursorHandle_ = nullptr;
    double lastRender_ = 0;
    HWND notify_ = nullptr;
    HWND streamWnd_ = nullptr;
    ComPtr<IDXGISwapChain1> streamSwap_;
    float rotation_ = 1.0f;
    bool contentShown_ = false;
    bool magMode_ = false;
    std::vector<uint32_t> magPixels_;
    std::atomic<bool> healthy_{true};
};
