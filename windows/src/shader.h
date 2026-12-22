// CRT shader (HLSL) - macOS sürümündeki Metal shader'ın birebir karşılığı.
// Çalışma anında D3DCompile ile derlenir (Windows 10+ ile gelen d3dcompiler_47.dll).
#pragma once

// HLSL sabit tamponu 16 byte hizalı olmalı: 29 float + 3 dolgu = 32 float
struct Uniforms {
    float resX = 0, resY = 0, time = 0, scale = 2;
    float curvature = 0, scanline = 0, mask = 0, pixelSize = 1;
    float flicker = 0, vignette = 0, chroma = 0, bloom = 0;
    float noise = 0, brightness = 1, saturation = 1, rollBand = 0;
    float cornerRadius = 0, mono = 0, tintR = 1, tintG = 1;
    float tintB = 1, jitter = 0, flickerSpeed = 12, warp = 0;
    float curOn = 0, curX = 0, curY = 0, curW = 0;
    float curH = 0, srcW = 1, srcH = 1, rotation = 1;   // srcW/H: yakalanan görüntünün ekrandaki payı (1 = tamamı)
};
static_assert(sizeof(Uniforms) % 16 == 0, "Uniforms 16 byte hizalı olmalı");

static const char* kCRTShaderSource = R"HLSL(
cbuffer U : register(b0) {
    float resX, resY, time, scale;
    float curvature, scanline, mask, pixelSize;
    float flicker, vignette, chroma, bloom;
    float noise, brightness, saturation, rollBand;
    float cornerRadius, mono, tintR, tintG;
    float tintB, jitter, flickerSpeed, warp;
    float curOn, curX, curY, curW;
    float curH, srcW, srcH, rotation;
};

Texture2D tex : register(t0);
Texture2D cur : register(t1);
SamplerState smp : register(s0);

struct VOut { float4 pos : SV_Position; };

VOut vmain(uint vid : SV_VertexID) {
    float2 p[4] = { float2(-1,-1), float2(-1,1), float2(1,-1), float2(1,1) };
    VOut o; o.pos = float4(p[vid], 0, 1); return o;
}

float h21(float2 p) {
    return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
}

// Dikey/ters monitörlerde yakalanan görüntü döndürülmemiş gelir (DXGI_MODE_ROTATION: 2=90, 3=180, 4=270)
float3 S(float2 uv) {
    float2 r = uv;
    if (rotation > 3.5)      r = float2(1.0 - uv.y, uv.x);
    else if (rotation > 2.5) r = 1.0 - uv;
    else if (rotation > 1.5) r = float2(uv.y, 1.0 - uv.x);
    return tex.Sample(smp, r * float2(srcW, srcH)).rgb;
}

float4 fmain(VOut i) : SV_Target {
    float2 res = float2(resX, resY);
    float2 fragPx = i.pos.xy;
    float2 uv = fragPx / res;
    float t = time;

    // --- Kavis (barrel distortion) ---
    // c0: ekranın gerçek koordinatı, cw: bükülmüş koordinat.
    float2 c0 = uv * 2.0 - 1.0;
    float k = curvature * 0.12;
    float2 cw = c0 * (1.0 + c0.yx * c0.yx * float2(k * 0.85, k));
    bool doWarp = warp > 0.5;
    float2 c = doWarp ? cw : c0;
    float2 cuv = c * 0.5 + 0.5;
    float2 wuv = cw * 0.5 + 0.5;

    // --- Yuvarlatılmış tüp kenarı ---
    float2 hp = res * 0.5;
    float2 p = c * hp;
    float r = cornerRadius * min(res.x, res.y) * (doWarp ? 0.08 : 0.025) + 1.0;
    float2 q = abs(p) - (hp - r);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float border = 1.0 - smoothstep(-1.5 * scale, 0.5, d);
    if (border <= 0.0) return float4(0, 0, 0, 1);

    // --- Piksellenme ---
    float ps = max(pixelSize, 1.0);
    float2 spx = cuv * res;

    // Yatay sinyal kayması (jitter)
    if (jitter > 0.001) {
        float ln = floor(spx.y / max(ps, 2.0));
        float j = h21(float2(ln, floor(t * 20.0))) - 0.5;
        float burst = step(0.92, h21(float2(floor(t * 3.0), 7.0)));
        spx.x += j * jitter * (2.0 + burst * 14.0) * scale;
    }

    float2 suv = ps > 1.01 ? (floor(spx / ps) + 0.5) * ps / res : spx / res;

    // --- Renk sapması ---
    float2 ca = (cuv - 0.5) * chroma * 0.008 + float2(chroma * 0.6 * scale / res.x, 0);
    float3 col;
    col.r = S(suv + ca).r;
    col.g = S(suv).g;
    col.b = S(suv - ca).b;

    // --- Yazılım imleci (içerik koordinatında, bükülmeyle birlikte) ---
    if (curOn > 0.5) {
        float2 lc = (cuv - float2(curX, curY)) / float2(curW, curH);
        if (all(lc >= 0.0) && all(lc <= 1.0)) {
            float4 cc = cur.Sample(smp, lc);   // önceden çarpılmış (premultiplied) alfa
            col = col * (1.0 - cc.a) + cc.rgb;
        }
    }

    // --- Bloom / fosfor parlaması ---
    if (bloom > 0.001) {
        float3 b = 0.0;
        float2 rad = (2.5 * scale + ps) / res;
        b += S(suv + float2( rad.x,  rad.y) * 1.6);
        b += S(suv + float2(-rad.x,  rad.y) * 1.6);
        b += S(suv + float2( rad.x, -rad.y) * 1.6);
        b += S(suv + float2(-rad.x, -rad.y) * 1.6);
        b *= 0.25;
        col += b * b * bloom * 0.9;
    }

    // --- Monokrom fosfor ---
    float lum = dot(col, float3(0.299, 0.587, 0.114));
    float3 tint = float3(tintR, tintG, tintB);
    col = lerp(col, lum * tint * 1.25, mono);

    // --- Doygunluk ---
    lum = dot(col, float3(0.299, 0.587, 0.114));
    col = lerp(lum.xxx, col, saturation);

    // --- Tarama çizgileri (kavisle birlikte bükülür) ---
    float period = max(ps, 1.5 * scale);
    float sl = 0.5 + 0.5 * cos(6.2831853 * (wuv.y * res.y) / period);
    col *= 1.0 - scanline * 0.75 * (1.0 - sl) * (1.0 - 0.45 * saturate(lum));
    col *= 1.0 + scanline * 0.25;

    // --- Gölge maskesi (aperture grille RGB şeritleri) ---
    if (mask > 0.001) {
        int m = (int)fmod(floor(fragPx.x), 3.0);
        float a = 1.0 - mask * 0.65;
        float3 mk = float3(m == 0 ? 1.0 : a, m == 1 ? 1.0 : a, m == 2 ? 1.0 : a);
        col *= mk * (1.0 + mask * 0.45);
    }

    // --- Vinyet ---
    float vl = length(cw * 0.72);
    float v = 1.0 - vignette * 0.55 * vl * vl * vl;
    col *= clamp(v, 0.15, 1.0);

    // --- Titreme (flicker) ---
    float pulse = 0.5 + 0.5 * sin(6.2831853 * flickerSpeed * t);
    float rnd = h21(float2(floor(t * 60.0), 3.1));
    float wave = 0.5 + 0.5 * sin(cuv.y * 6.0 - t * flickerSpeed * 1.3);
    float f = 1.0 - flicker * (0.09 * pulse + 0.05 * rnd + 0.03 * wave);
    col *= f;

    // --- Yuvarlanan parlak bant ---
    if (rollBand > 0.001) {
        float by = frac(t * 0.06);
        float dy = cuv.y - by;
        dy = dy - round(dy);
        col *= 1.0 + rollBand * 0.10 * exp(-dy * dy * 120.0);
    }

    // --- Parazit / grain ---
    col += (h21(fragPx + frac(t * 7.13) * 513.0) - 0.5) * noise * 0.12;

    col *= brightness;
    return float4(saturate(col) * border, 1.0);
}
)HLSL";
