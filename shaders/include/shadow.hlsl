// Shadows without rays: cascades of the sun around the camera, two maps from above (solid things and leaves) and the six faces of up to four lamps, all in one atlas. See passes/shadow.hlsl.
#ifndef CORE_SHADOW_HLSL
#define CORE_SHADOW_HLSL
#include "include/common.hlsl"
#define SHADOW_CASCADES 4
#define SHADOW_TOP 4
#define SHADOW_LEAVES 5
#define SHADOW_LAMPS 6 // first face of the first lamp
ShadowView shadowView(uint i) { StructuredBuffer<ShadowView> b = ResourceDescriptorHeap[g_frame.shadowViews]; return b[i]; }
float2 atlasUv(ShadowView v, float2 ndc) { return clamp(ndc * float2(0.5, -0.5) + 0.5, 0.0015, 0.9985) * v.rect.xy + v.rect.zw; }
float2 vogel(uint i, uint n, float turn) { const float r = sqrt((i + 0.5) / n), a = i * 2.39996323 + turn * 2 * PI; return r * float2(cos(a), sin(a)); }
// The finest cascade from c on that covers p; q = place in it. The two finest leave out what is far up towards the sun (origin.x): one looks for that in the next, and there only for things above that height
bool sunCascade(float3 p, float3 n, inout uint c, out ShadowView v, out float3 q) {
    for (; c < SHADOW_CASCADES; c++) { v = shadowView(c); if (v.info.x <= 0) continue; q = mul(v.clip, float4(p + n * v.info.x * 1.4, 1)).xyz; if (max(abs(q.x), abs(q.y)) < 0.97 && q.z > 0) return true; } v = (ShadowView)0; q = 0; return false;
}
float sunVisible(float3 p) { ShadowView v; float3 q; if (g_frame.shadowMap == NO_INDEX) return 1; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap]; float above = -1e9; for (uint c = 0; above < 1e8 && sunCascade(p, 0, c, v, q); c++) { if (t.SampleLevel(s_point, atlasUv(v, q.xy), 0) > max(q.z + v.info.x * 1.5 / v.info.y, (above - v.origin.y) / v.info.y)) return 0; above = v.origin.x; } return 1; } // one sample, for fog and particles
float sunShadow(float3 p, float3 n, float turn, out float far) { // soft: the further away what casts the shadow, the wider its edge. far: metres to it
    far = 0; ShadowView v; float3 q; if (g_frame.shadowMap == NO_INDEX) return 1; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap]; float all = 1, above = -1e9;
    for (uint c = 0; above < 1e8 && all > 0.004 && sunCascade(p, n, c, v, q); c++) {
        const float texel = v.info.x, from = (above - v.origin.y) / v.info.y, bias = texel * 1.2 / v.info.y, soft = max(g_frame.sunColor.w, 0.003) * 1.6, search = clamp(soft * 14, 2.5 * texel, 14 * texel), k = 2 * v.info.w; float sum = 0, hits = 0; above = v.origin.x; // k: metres to the -1..1 of the cascade
        for (uint i = 0; i < 6; i++) { const float z = t.SampleLevel(s_point, atlasUv(v, q.xy + vogel(i, 6, turn) * search * k), 0), d = (z - q.z) * v.info.y; if (d > texel * 1.5 && z > from) { sum += 1 / d; hits += 1 / (d * d); } } if (hits == 0) continue; const float m = sum / hits; far = far > 0 ? min(far, m) : m; /* the closest thing decides, see passes/sun.hlsl */
        const float r = clamp(m * soft, 1.1 * texel, search), limit = max(q.z + bias * (1 + r / texel * 0.6), from); float lit = 0; for (uint j = 0; j < 8; j++) { const float4 d = t.GatherRed(s_clamp, atlasUv(v, q.xy + vogel(j, 8, turn) * r * k)); lit += dot(step(d, limit), 0.25); } all *= lit / 8;
    } return all;
}
float sunShadow(float3 p, float3 n, float turn) { float far; return sunShadow(p, n, turn, far); }
float lampShadow(uint light, float3 p, float3 n, float turn) {
    if (g_frame.shadowMap == NO_INDEX) return 1; uint slot = 4; for (uint s = 0; s < 4; s++) if (g_frame.lampShadows[s] == light) slot = s; if (slot == 4) return 1; ShadowView v = shadowView(SHADOW_LAMPS + slot * 6); if (v.info.w <= 0) return 1;
    const float3 d = p + n * 0.02 - v.origin.xyz, a = abs(d); const uint f = a.x >= max(a.y, a.z) ? (d.x > 0 ? 0 : 1) : a.y >= a.z ? (d.y > 0 ? 2 : 3) : (d.z > 0 ? 4 : 5); if (f) v = shadowView(SHADOW_LAMPS + slot * 6 + f);
    const float4 q = mul(v.clip, float4(p + n * (0.01 + 2.5 * max3(a) * v.info.x), 1)); if (q.w <= 0.02) return 1; const float2 c = q.xy / q.w; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap]; const float far = q.w - 0.015 - q.w * v.info.x * 2; float lit = 0;
    for (uint j = 0; j < 4; j++) { const float4 z = v.info.z / max(t.GatherRed(s_clamp, atlasUv(v, c + vogel(j, 4, turn) * 5 * v.info.x)), 1e-6); lit += dot(step(far, z), 0.25); } return lit / 4;
}
// ---- what is above: for the light of the sky, rain and puddles ----
float topHeight(uint map, float2 xz) { ShadowView v = shadowView(map); if (v.info.x <= 0) return -1e6; const float3 q = mul(v.clip, float4(xz.x, 0, xz.y, 1)).xyz; if (max(abs(q.x), abs(q.y)) > 0.99) return -1e6; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap]; const float z = t.SampleLevel(s_point, atlasUv(v, q.xy), 0); return z <= 0 ? -1e6 : v.origin.y + z * v.info.y; }
float skyVisibility(float3 p, float turn) { // how much of the sky is not hidden by roofs, bridges and trees
    if (g_frame.shadowMap == NO_INDEX) return 1; float open = 0, leaves = 0; const float above = topHeight(SHADOW_TOP, p.xz) > p.y + 0.6 ? 0.42 : 1;
    for (uint i = 0; i < 8; i++) { const float2 o = vogel(i, 8, turn); const float r = 0.25 + 4.5 * dot(o, o); const float2 at = p.xz + normalize(o) * r; const float h = topHeight(SHADOW_TOP, at) - p.y; open += 1 - saturate((h - 0.25 - 0.25 * r) / (0.35 + 0.8 * r)); leaves += topHeight(SHADOW_LEAVES, p.xz + o * 7) - p.y > 1.5 ? 1 : 0; }
    return open / 8 * above * (1 - 0.055 * leaves);
}
// ---- which part of the sky a place sees, for any direction: cells around the camera, see passes/skyopen.hlsl ----
#define OPEN_CELLS int3(64, 32, 64)
#define OPEN_CELL 0.75 // metres
float openShare(float3 p) { // the share of the sky that a place in the air sees; one lookup
    const float plain = topHeight(SHADOW_TOP, p.xz) > p.y + 0.3 ? 0.3 : 1; if (g_frame.openCells.w == 0) return plain; const float3 c = p / OPEN_CELL - float3(g_frame.openCells.xyz); if (any(c < 1) || any(c > float3(OPEN_CELLS) - 1)) return plain; Texture3D<float4> t = ResourceDescriptorHeap[g_frame.openMap]; return t.SampleLevel(s_wrap, p / (OPEN_CELL * float3(OPEN_CELLS)), 0).w;
}
bool glowOnTheWay(float3 p, float3 n, float3 d, float from, float turn, out float3 light, out float hit) { // the first cell in this direction in which the camera has seen a surface. n: cells beside the surface at p do not count
    light = 0; hit = 0; if (g_frame.openCells.w == 0) return false; Texture3D<float4> t = ResourceDescriptorHeap[g_frame.glowMap]; float a = max(from, OPEN_CELL * 0.8) + turn * 0.5;
    for (uint i = 0; i < 16; i++) { const int3 c = int3(floor((p + d * a) / OPEN_CELL)); if (any(c < g_frame.openCells.xyz) || any(c >= g_frame.openCells.xyz + OPEN_CELLS)) return false; if (dot((float3(c) + 0.5) * OPEN_CELL - p, n) > OPEN_CELL * 0.6) { const float4 v = t[c & (OPEN_CELLS - 1)]; if (v.a > 0) { light = v.rgb; hit = a; return true; } } a += 0.5 + a * 0.06; } return false;
}
bool underRoof(float3 p) { return topHeight(SHADOW_TOP, p.xz) > p.y + 0.3; }
bool throughRoof(float3 p, float3 d) { // the cells are as large as a wall is thick, and light of the sky would come through them: the map from above knows better
    if (d.y < 0.05) return false; const float h = topHeight(SHADOW_TOP, p.xz); if (h < p.y + 0.2) return false; const float t = (h - p.y) / d.y; if (t > 12) return false; for (uint i = 1; i < 5; i++) if (topHeight(SHADOW_TOP, (p + d * t * (i / 4.0)).xz) < p.y + 0.2) return false; return true;
}
bool groundOnTheWay(float3 p, float3 d, float from, float turn, out float3 light, out float hit) { // what the map from above shows in this direction, in the sun or in the shadow
    light = 0; hit = 0; if (topHeight(SHADOW_TOP, p.xz) > p.y + 0.3) return false; float before = from; for (uint i = 0; i < 8; i++) { const float t = from + 40 * sq((i + 0.3 + 0.7 * turn) / 8); const float3 q = p + d * t; const float h = topHeight(SHADOW_TOP, q.xz); if (h < q.y) { before = t; continue; } if (h > q.y + (t - before) * -d.y + 0.5) return false; /* the side of something */
        const float3 at = float3(q.x, h, q.z); hit = t; light = g_frame.groundColor.rgb * lerp(sunVisible(at + float3(0, 0.05, 0)), 0.3 + 0.7 * openShare(at + float3(0, 0.5, 0)), g_frame.groundColor.w); return true; } return false;
}
float openness(float3 p, float3 n, float3 d, float turn) { // n: normal of the surface at p, or the direction in which there is free space
    if (throughRoof(p, d)) return 0; const float plain = d.y > -0.05 ? skyVisibility(p, turn) : 0; if (g_frame.openCells.w == 0) return plain; Texture3D<float4> t = ResourceDescriptorHeap[g_frame.openMap]; Texture3D<uint> aT = ResourceDescriptorHeap[g_frame.openAge];
    const float3 eye = normalize(g_frame.cameraPos.xyz - p), q = (p + n * 0.2 + eye * 0.15) / OPEN_CELL - 0.5; /* the way to the eye is free as well */ const int3 b = int3(floor(q)); const float3 f = q - b; float4 sum = 0; float w = 0, age = 0;
    for (uint i = 0; i < 8; i++) { const int3 o = int3(i & 1, i >> 1 & 1, i >> 2), c = b + o; if (any(c < g_frame.openCells.xyz) || any(c >= g_frame.openCells.xyz + OPEN_CELLS)) continue; const float3 k = lerp(1 - f, f, float3(o)); const float3 to = (float3(c) + 0.5) * OPEN_CELL - p; const float v = (k.x * k.y * k.z + 0.002) * (saturate(dot(to, n) * 6) + 1e-4) * (saturate(dot(to, eye) * 4 + 0.25) + 1e-3); /* cells behind the surface see something else */ const int3 at = c & (OPEN_CELLS - 1); sum += t[at] * v; age += float(aT[at]) * v; w += v; }
    if (w <= 0) return plain; sum /= w; age /= w; const float3 m = sum.xyz; const float c = sum.w; // the line that fits best to what the 64 directions said
    return lerp(plain, d.y > -0.05 ? saturate(4 * c - 6 * m.y + 3 * (m.x * d.x + m.z * d.z) + (12 * m.y - 6 * c) * max(d.y, 0)) : 0, saturate(age / 12 - 0.3));
}
#endif
