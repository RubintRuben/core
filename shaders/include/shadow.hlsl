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
bool sunCascade(float3 p, float3 n, out ShadowView v, out float3 q) { // the finest one that covers p; q = place in it
    for (uint c = 0; c < SHADOW_CASCADES; c++) { v = shadowView(c); if (v.info.x <= 0) continue; q = mul(v.clip, float4(p + n * v.info.x * 1.4, 1)).xyz; if (max(abs(q.x), abs(q.y)) < 0.97 && q.z > 0) return true; } v = (ShadowView)0; q = 0; return false;
}
float sunVisible(float3 p) { ShadowView v; float3 q; if (g_frame.shadowMap == NO_INDEX || !sunCascade(p, 0, v, q)) return 1; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap]; return t.SampleLevel(s_point, atlasUv(v, q.xy), 0) <= q.z + v.info.x * 1.5 / v.info.y ? 1 : 0; } // one sample, for fog and particles
float sunShadow(float3 p, float3 n, float turn) { // soft: the further away what casts the shadow, the wider its edge
    ShadowView v; float3 q; if (g_frame.shadowMap == NO_INDEX || !sunCascade(p, n, v, q)) return 1; Texture2D<float> t = ResourceDescriptorHeap[g_frame.shadowMap];
    const float texel = v.info.x, bias = texel * 1.2 / v.info.y, soft = max(g_frame.sunColor.w, 0.003) * 1.6, search = clamp(soft * 14, 2.5 * texel, 14 * texel), k = 2 * v.info.w; float sum = 0, hits = 0; // k: metres to the -1..1 of the cascade
    for (uint i = 0; i < 6; i++) { const float d = (t.SampleLevel(s_point, atlasUv(v, q.xy + vogel(i, 6, turn) * search * k), 0) - q.z) * v.info.y; if (d > texel * 1.5) { sum += d; hits++; } } if (hits == 0) return 1;
    const float r = clamp(sum / hits * soft, 1.1 * texel, search); float lit = 0; for (uint j = 0; j < 8; j++) { const float4 d = t.GatherRed(s_clamp, atlasUv(v, q.xy + vogel(j, 8, turn) * r * k)); lit += dot(step(d, q.z + bias * (1 + r / texel * 0.6)), 0.25); } return lit / 8;
}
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
#endif
