// Rain on surfaces: they get darker and smoother, water gathers in hollows, drops make rings.
#ifndef CORE_WEATHER_HLSL
#define CORE_WEATHER_HLSL
#include "include/shadow.hlsl"
float2 rainRings(float2 p, float time, float rain) { // slope of the rings that drops make in a puddle
    float2 g = 0; for (uint k = 0; k < 3; k++) { const float2 q = p * (5.0 + k * 1.7) + k * 13.7, c = floor(q); const float period = 0.55 + 0.17 * k, t = time / period + hash1(c + k * 31.0); const float2 d = q - c - 0.5 - (hash2(c + floor(t) * 7.3) - 0.5) * 0.6; if (hash1(c + floor(t) * 3.1 + 5) > rain) continue; const float l = length(d), a = frac(t), w = l - a * 0.5; g += d / max(l, 1e-3) * sin(w * 42) * exp(-w * w * 260) * sq(1 - a) * smoothstep(0.5, 0.35, l); } return g;
}
void applyWeather(inout Surface s, float pixelSize, bool leaf) {
    const float rain = g_frame.weather.x, wet = g_frame.weather.y; if (wet <= 0) return; const float3 p = s.position; float open = 1; if (g_frame.shadowMap != NO_INDEX) { open = 0; for (uint i = 0; i < 4; i++) open += topHeight(SHADOW_TOP, p.xz + (float2(i & 1, i >> 1) - 0.5) * 0.35) > p.y + 0.35 ? 0 : 0.25; }
    if (s.transmission > 0.5) { if (rain > 0 && s.geoNormal.y > 0.9) { const float2 r = rainRings(p.xz, g_frame.prevCameraPos.w, rain) * saturate(1.3 - pixelSize * 60) * 0.3 * open; s.normal = normalize(s.normal + float3(r.x, 0, r.y)); } return; }
    const float w = wet * open * saturate(0.35 + s.geoNormal.y * 0.9); if (w <= 0.001) return; const float porous = saturate(s.roughness * 1.3 - 0.35) * (1 - s.metallic); s.baseColor *= lerp(1, leaf ? 0.8 : 0.48, w * porous); s.roughness = lerp(s.roughness, leaf ? 0.45 : max(s.roughness * 0.45, 0.12), w * (leaf ? 0.7 : 0.85)); if (leaf) return;
    const float hollow = noise(p.xz * 0.55) * 0.62 + noise(p.xz * 1.9 + 7) * 0.25 + noise(p.xz * 7) * 0.13, deep = smoothstep(0.62, 0.7, hollow + (wet - 1) * 0.3) * smoothstep(0.93, 0.985, s.geoNormal.y) * open; if (deep <= 0) return;
    float3 n = lerp(s.normal, float3(0, 1, 0), 0.94); const float2 r = rainRings(p.xz, g_frame.prevCameraPos.w, rain) * saturate(1 - pixelSize * 60) * 0.35; n = normalize(n + float3(r.x, 0, r.y)); s.normal = normalize(lerp(s.normal, n, deep)); s.roughness = lerp(s.roughness, 0.03, deep); s.baseColor *= lerp(1, 0.7, deep);
}
#endif
