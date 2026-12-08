// CRT shader çekirdeği - macOS (Metal) ve Windows (HLSL) sürümlerinin birebir karşılığı.
// X11 (GLSL 1.30), GNOME (Cogl snippet) ve Hyprland (GLSL ES 3.00) aynı dosyayı kullanır;
// bu yüzden sadece hepsinin desteklediği GLSL özellikleri var (round, %, int dizileri yok).
//
// Sarmalayıcının tanımlaması gerekenler:
//   CRT_SAMPLE(uv)  -> vec3   ekran içeriği, uv: 0..1, sol üst köşe orijin, monitöre göre
//   CRT_CURSOR(uv)  -> vec4   (CRT_HAS_CURSOR tanımlıysa) önceden çarpılmış alfa imleç
//   ayar adları (curvature, scanline, ...) uniform ya da sabit olarak

float crt_h21(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

// fragPx: monitör içinde piksel, sol üst orijin. res: monitörün çizim çözünürlüğü.
vec4 crt_main(vec2 fragPx, vec2 res, float t) {
    vec2 uv = fragPx / res;

    // --- Kavis (barrel distortion) ---
    vec2 c0 = uv * 2.0 - 1.0;
    float k = curvature * 0.12;
    vec2 cw = c0 * (1.0 + c0.yx * c0.yx * vec2(k * 0.85, k));
    bool doWarp = warp > 0.5;
    vec2 c = doWarp ? cw : c0;
    vec2 cuv = c * 0.5 + 0.5;
    vec2 wuv = cw * 0.5 + 0.5;

    // --- Yuvarlatılmış tüp kenarı ---
    vec2 hp = res * 0.5;
    vec2 p = c * hp;
    float r = cornerRadius * min(res.x, res.y) * (doWarp ? 0.08 : 0.025) + 1.0;
    vec2 q = abs(p) - (hp - r);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float border = 1.0 - smoothstep(-1.5 * scale, 0.5, d);
    if (border <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);

    // --- Piksellenme ---
    float ps = max(pixelSize, 1.0);
    vec2 spx = cuv * res;

    // Yatay sinyal kayması (jitter)
    if (jitter > 0.001) {
        float ln = floor(spx.y / max(ps, 2.0));
        float j = crt_h21(vec2(ln, floor(t * 20.0))) - 0.5;
        float burst = step(0.92, crt_h21(vec2(floor(t * 3.0), 7.0)));
        spx.x += j * jitter * (2.0 + burst * 14.0) * scale;
    }

    vec2 suv = ps > 1.01 ? (floor(spx / ps) + 0.5) * ps / res : spx / res;

    // --- Renk sapması ---
    vec2 ca = (cuv - 0.5) * chroma * 0.008 + vec2(chroma * 0.6 * scale / res.x, 0.0);
    vec3 col;
    col.r = CRT_SAMPLE(suv + ca).r;
    col.g = CRT_SAMPLE(suv).g;
    col.b = CRT_SAMPLE(suv - ca).b;

#ifdef CRT_HAS_CURSOR
    // --- Yazılım imleci (içerik koordinatında, bükülmeyle birlikte) ---
    if (curOn > 0.5) {
        vec2 lc = (cuv - vec2(curX, curY)) / vec2(curW, curH);
        if (lc.x >= 0.0 && lc.y >= 0.0 && lc.x <= 1.0 && lc.y <= 1.0) {
            vec4 cc = CRT_CURSOR(lc);
            col = col * (1.0 - cc.a) + cc.rgb;
        }
    }
#endif

    // --- Bloom / fosfor parlaması ---
    if (bloom > 0.001) {
        vec2 rad = (2.5 * scale + ps) / res * 1.6;
        vec3 b = CRT_SAMPLE(suv + vec2( rad.x,  rad.y))
               + CRT_SAMPLE(suv + vec2(-rad.x,  rad.y))
               + CRT_SAMPLE(suv + vec2( rad.x, -rad.y))
               + CRT_SAMPLE(suv + vec2(-rad.x, -rad.y));
        b *= 0.25;
        col += b * b * bloom * 0.9;
    }

    // --- Monokrom fosfor ---
    float lum = dot(col, vec3(0.299, 0.587, 0.114));
    vec3 tint = vec3(tintR, tintG, tintB);
    col = mix(col, lum * tint * 1.25, mono);

    // --- Doygunluk ---
    lum = dot(col, vec3(0.299, 0.587, 0.114));
    col = mix(vec3(lum), col, saturation);

    // --- Tarama çizgileri (kavisle birlikte bükülür) ---
    float period = max(ps, 1.5 * scale);
    float sl = 0.5 + 0.5 * cos(6.2831853 * (wuv.y * res.y) / period);
    col *= 1.0 - scanline * 0.75 * (1.0 - sl) * (1.0 - 0.45 * clamp(lum, 0.0, 1.0));
    col *= 1.0 + scanline * 0.25;

    // --- Gölge maskesi (aperture grille RGB şeritleri) ---
    if (mask > 0.001) {
        float m = mod(floor(fragPx.x), 3.0);
        float a = 1.0 - mask * 0.65;
        vec3 mk = vec3(m < 0.5 ? 1.0 : a, (m > 0.5 && m < 1.5) ? 1.0 : a, m > 1.5 ? 1.0 : a);
        col *= mk * (1.0 + mask * 0.45);
    }

    // --- Vinyet ---
    float vl = length(cw * 0.72);
    float v = 1.0 - vignette * 0.55 * vl * vl * vl;
    col *= clamp(v, 0.15, 1.0);

    // --- Titreme (flicker) ---
    float pulse = 0.5 + 0.5 * sin(6.2831853 * flickerSpeed * t);
    float rnd = crt_h21(vec2(floor(t * 60.0), 3.1));
    float wave = 0.5 + 0.5 * sin(cuv.y * 6.0 - t * flickerSpeed * 1.3);
    col *= 1.0 - flicker * (0.09 * pulse + 0.05 * rnd + 0.03 * wave);

    // --- Yuvarlanan parlak bant ---
    if (rollBand > 0.001) {
        float by = fract(t * 0.06);
        float dy = cuv.y - by;
        dy = dy - floor(dy + 0.5);
        col *= 1.0 + rollBand * 0.10 * exp(-dy * dy * 120.0);
    }

    // --- Parazit / grain ---
    col += (crt_h21(fragPx + fract(t * 7.13) * 513.0) - 0.5) * noise * 0.12;

    col *= brightness;
    return vec4(clamp(col, 0.0, 1.0) * border, 1.0);
}
