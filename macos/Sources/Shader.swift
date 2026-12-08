// CRT shader, runtime'da derleniyor (Xcode gerekmez, Command Line Tools yeterli).

struct Uniforms {
    var resX: Float = 0
    var resY: Float = 0
    var time: Float = 0
    var scale: Float = 2
    var curvature: Float = 0
    var scanline: Float = 0
    var mask: Float = 0
    var pixelSize: Float = 1
    var flicker: Float = 0
    var vignette: Float = 0
    var chroma: Float = 0
    var bloom: Float = 0
    var noise: Float = 0
    var brightness: Float = 1
    var saturation: Float = 1
    var rollBand: Float = 0
    var cornerRadius: Float = 0
    var mono: Float = 0
    var tintR: Float = 1
    var tintG: Float = 1
    var tintB: Float = 1
    var jitter: Float = 0
    var flickerSpeed: Float = 12
    var warp: Float = 0
    var curOn: Float = 0
    var curX: Float = 0
    var curY: Float = 0
    var curW: Float = 0
    var curH: Float = 0
}

let crtShaderSource = """
#include <metal_stdlib>
using namespace metal;

struct VOut { float4 pos [[position]]; };

vertex VOut vmain(uint vid [[vertex_id]]) {
    float2 p[4] = { float2(-1,-1), float2(1,-1), float2(-1,1), float2(1,1) };
    VOut o; o.pos = float4(p[vid], 0, 1); return o;
}

struct U {
    float resX, resY, time, scale;
    float curvature, scanline, mask, pixelSize;
    float flicker, vignette, chroma, bloom;
    float noise, brightness, saturation, rollBand;
    float cornerRadius, mono, tintR, tintG;
    float tintB, jitter, flickerSpeed, warp;
    float curOn, curX, curY, curW, curH;
};

static float h21(float2 p) {
    return fract(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
}

fragment float4 fmain(VOut in [[stage_in]],
                      texture2d<float> tex [[texture(0)]],
                      texture2d<float> cur [[texture(1)]],
                      sampler smp [[sampler(0)]],
                      constant U& u [[buffer(0)]]) {
    float2 res = float2(u.resX, u.resY);
    float2 fragPx = in.pos.xy;
    float2 uv = fragPx / res;
    float t = u.time;

    // --- Kavis (barrel distortion) ---
    // c0: ekranın gerçek koordinatı, cw: bükülmüş koordinat.
    // warp kapalıyken (tıklama uyumlu) görüntü c0'dan okunur, yani her şey gerçek yerinde kalır;
    // tarama çizgileri, maske ve vinyet yine cw ile bükülür, kavis hissi oradan gelir.
    float2 c0 = uv * 2.0 - 1.0;
    float k = u.curvature * 0.12;
    float2 cw = c0 * (1.0 + c0.yx * c0.yx * float2(k * 0.85, k));
    bool warp = u.warp > 0.5;
    float2 c = warp ? cw : c0;
    float2 cuv = c * 0.5 + 0.5;
    float2 wuv = cw * 0.5 + 0.5;

    // --- Yuvarlatılmış tüp kenarı ---
    // Tıklama uyumlu modda köşe yuvarlaklığı küçük tutulur ki köşedeki düğmeler görünür kalsın
    float2 hp = res * 0.5;
    float2 p = c * hp;
    float r = u.cornerRadius * min(res.x, res.y) * (warp ? 0.08 : 0.025) + 1.0;
    float2 q = abs(p) - (hp - r);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float border = 1.0 - smoothstep(-1.5 * u.scale, 0.5, d);
    if (border <= 0.0) return float4(0, 0, 0, 1);

    // --- Piksellenme ---
    float ps = max(u.pixelSize, 1.0);
    float2 spx = cuv * res;

    // Yatay sinyal titremesi (jitter)
    if (u.jitter > 0.001) {
        float line = floor(spx.y / max(ps, 2.0));
        float j = h21(float2(line, floor(t * 20.0))) - 0.5;
        float burst = step(0.92, h21(float2(floor(t * 3.0), 7.0)));
        spx.x += j * u.jitter * (2.0 + burst * 14.0) * u.scale;
    }

    float2 suv = ps > 1.01 ? (floor(spx / ps) + 0.5) * ps / res : spx / res;

    // --- Renk sapması (chromatic aberration) ---
    float2 ca = (cuv - 0.5) * u.chroma * 0.008 + float2(u.chroma * 0.6 * u.scale / res.x, 0);
    float3 col;
    col.r = tex.sample(smp, suv + ca).r;
    col.g = tex.sample(smp, suv).g;
    col.b = tex.sample(smp, suv - ca).b;

    // --- Yazılım imleci (içerik koordinatında, yani bükülmeyle birlikte) ---
    if (u.curOn > 0.5) {
        float2 lc = (cuv - float2(u.curX, u.curY)) / float2(u.curW, u.curH);
        if (all(lc >= 0.0) && all(lc <= 1.0)) {
            float4 cc = cur.sample(smp, lc);
            col = col * (1.0 - cc.a) + cc.rgb;
        }
    }

    // --- Bloom / fosfor parlaması ---
    if (u.bloom > 0.001) {
        float3 b = float3(0);
        float2 rad = (2.5 * u.scale + ps) / res;
        b += tex.sample(smp, suv + float2( rad.x,  rad.y) * 1.6).rgb;
        b += tex.sample(smp, suv + float2(-rad.x,  rad.y) * 1.6).rgb;
        b += tex.sample(smp, suv + float2( rad.x, -rad.y) * 1.6).rgb;
        b += tex.sample(smp, suv + float2(-rad.x, -rad.y) * 1.6).rgb;
        b *= 0.25;
        col += b * b * u.bloom * 0.9;
    }

    // --- Monokrom fosfor ---
    float lum = dot(col, float3(0.299, 0.587, 0.114));
    float3 tint = float3(u.tintR, u.tintG, u.tintB);
    col = mix(col, lum * tint * 1.25, u.mono);

    // --- Doygunluk ---
    lum = dot(col, float3(0.299, 0.587, 0.114));
    col = mix(float3(lum), col, u.saturation);

    // --- Tarama çizgileri (kavisle birlikte bükülür) ---
    float period = max(ps, 1.5 * u.scale);
    float sl = 0.5 + 0.5 * cos(6.2831853 * (wuv.y * res.y) / period);
    col *= 1.0 - u.scanline * 0.75 * (1.0 - sl) * (1.0 - 0.45 * clamp(lum, 0.0, 1.0));
    col *= 1.0 + u.scanline * 0.25;

    // --- Gölge maskesi (aperture grille RGB şeritleri) ---
    if (u.mask > 0.001) {
        int m = int(fmod(floor(fragPx.x), 3.0));
        float3 mk = float3(1.0 - u.mask * 0.65);
        mk[m] = 1.0;
        col *= mk * (1.0 + u.mask * 0.45);
    }

    // --- Vinyet ---
    // Yumuşak vinyet: köşeler biraz kararır ama okunur kalır
    float vl = length(cw * 0.72);
    float v = 1.0 - u.vignette * 0.55 * vl * vl * vl;
    col *= clamp(v, 0.15, 1.0);

    // --- Titreme (flicker) ---
    // Düzenli nabız (flickerSpeed Hz) + kare başına rastgele sıçrama + ekranda yukarı kayan hafif parlaklık dalgası
    float pulse = 0.5 + 0.5 * sin(6.2831853 * u.flickerSpeed * t);
    float rnd = h21(float2(floor(t * 60.0), 3.1));
    float wave = 0.5 + 0.5 * sin(cuv.y * 6.0 - t * u.flickerSpeed * 1.3);
    float f = 1.0 - u.flicker * (0.09 * pulse + 0.05 * rnd + 0.03 * wave);
    col *= f;

    // --- Yuvarlanan parlak bant ---
    if (u.rollBand > 0.001) {
        float by = fract(t * 0.06);
        float dy = cuv.y - by;
        dy = dy - round(dy);
        col *= 1.0 + u.rollBand * 0.10 * exp(-dy * dy * 120.0);
    }

    // --- Parazit / grain ---
    col += (h21(fragPx + fract(t * 7.13) * 513.0) - 0.5) * u.noise * 0.12;

    col *= u.brightness;
    return float4(clamp(col, 0.0, 1.0) * border, 1.0);
}
"""
