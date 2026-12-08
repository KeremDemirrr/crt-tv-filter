#!/bin/bash
# Üç shader çeşidini glslangValidator ile derle
set -e
CORE=/src/shared/crt_core.glsl
cd /tmp
UNI="uniform float time, scale, curvature, scanline, mask, pixelSize, flicker, vignette, chroma, bloom;
uniform float noise, brightness, saturation, rollBand, cornerRadius, mono, tintR, tintG, tintB;
uniform float jitter, flickerSpeed, warp;"
# Hyprland (GLSL ES 3.00, sabitler gömülü) - uygulamanın ürettiği metnin aynısı
{
cat <<H
#version 300 es
precision highp float;
in vec2 v_texcoord;
uniform sampler2D tex;
uniform float time;
out vec4 fragColor;
const float scale = 1.0;
const float curvature = 0.35; const float scanline = 0.45; const float mask = 0.3;
const float pixelSize = 1.0; const float flicker = 0.3; const float flickerSpeed = 12.0;
const float vignette = 0.45; const float chroma = 0.3; const float bloom = 0.3;
const float noise = 0.15; const float brightness = 1.1; const float saturation = 1.05;
const float rollBand = 0.25; const float cornerRadius = 0.45; const float mono = 0.0;
const float tintR = 0.25; const float tintG = 1.0; const float tintB = 0.35;
const float jitter = 0.0; const float warp = 1.0;
#define CRT_SAMPLE(uv) texture(tex, vec2((uv).x, 1.0 - (uv).y)).rgb
H
cat $CORE
cat <<'H'
void main() {
    vec2 res = vec2(textureSize(tex, 0));
    vec2 uv = vec2(v_texcoord.x, 1.0 - v_texcoord.y);
    fragColor = crt_main(uv * res, res, time);
}
H
} > hypr.frag
glslangValidator hypr.frag && echo "HYPRLAND OK"

# GNOME / Cogl: GLES2 (GLSL ES 1.00) ve masaüstü GL (GLSL 1.40) önekleriyle
DECL=$(sed -n '/const DECLARATIONS = () => `/,/^`;/p' /src/gnome-extension/crt@local.crtfilter/extension.js | sed '1d;$d' | sed 's/\${coreSource}//')
CODE=$(sed -n '/^const CODE = `/,/^`;/p' /src/gnome-extension/crt@local.crtfilter/extension.js | sed '1d;$d')
for hdr in "#version 100
precision highp float;
uniform sampler2D cogl_sampler0;
varying vec4 cogl_tex_coord_in[1];
#define cogl_color_out gl_FragColor" "#version 140
uniform sampler2D cogl_sampler0;
in vec4 cogl_tex_coord_in[1];
out vec4 cogl_color_out;
#define texture2D texture"; do
  { echo "$hdr"; echo "$DECL"; cat $CORE; echo "void main() {"; echo "$CODE"; echo "}"; } > gnome.frag
  glslangValidator gnome.frag && echo "GNOME OK ($(head -1 gnome.frag))"
done
