// Projects the decals of a pixel onto its surface. The box is one unit in object space, the picture lies in its xz plane and is projected along y.
#ifndef CORE_DECAL_HLSL
#define CORE_DECAL_HLSL
#include "include/material.hlsl"
void applyDecals(uint2 px, inout Surface s, float3 posDx, float3 posDy) {
    StructuredBuffer<uint> tiles = ResourceDescriptorHeap[g_frame.decalTiles]; StructuredBuffer<Decal> ds = ResourceDescriptorHeap[g_frame.decals]; const uint at = ((px.y >> 5) * ((uint(g_frame.renderW) + 31) / 32) + (px.x >> 5)) * DECAL_WORDS;
    for (uint w = 0; w < DECAL_WORDS; w++) for (uint bits = tiles[at + w]; bits; bits &= bits - 1) {
        const Decal d = ds[w * 32 + firstbitlow(bits)]; const float3 l = mulPoint(d.toLocal, s.position); if (any(abs(l) > 0.5)) continue; const float3 ax = safeNormalize(d.toLocal[0].xyz), up = safeNormalize(d.toLocal[1].xyz), az = safeNormalize(d.toLocal[2].xyz); const float facing = dot(s.geoNormal, up);
        float a = d.color.a * saturate((facing - d.fade.x) / 0.15) * saturate((0.5 - abs(l.y)) * d.fade.y); if (a <= 0) continue; const float2 uv = l.xz + 0.5, dx = float2(dot(d.toLocal[0].xyz, posDx), dot(d.toLocal[2].xyz, posDx)), dy = float2(dot(d.toLocal[0].xyz, posDy), dot(d.toLocal[2].xyz, posDy)); float3 c = d.color.rgb;
        if (d.texBase != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(d.texBase)]; const float4 x = t.SampleGrad(s_aniso, uv, dx, dy); c *= x.rgb; a *= x.a; } if (a <= 0) continue;
        s.baseColor = lerp(s.baseColor, c, a * d.surface.w); s.emissive += c * d.surface.z * a; float r = d.surface.x, m = d.surface.y; if (d.texOrm != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(d.texOrm)]; const float3 o = t.SampleGrad(s_aniso, uv, dx, dy).rgb; r = o.g; m = o.b; } if (r >= 0) s.roughness = lerp(s.roughness, max(r, 0.02), a); if (m >= 0) s.metallic = lerp(s.metallic, m, a);
        if (d.texNormal != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(d.texNormal)]; float2 k = t.SampleGrad(s_aniso, uv, dx, dy).xy * 2 - 1; k *= a; const float3 tx = safeNormalize(ax - s.normal * dot(ax, s.normal)), tz = safeNormalize(az - s.normal * dot(az, s.normal)); s.normal = normalize(tx * k.x - tz * k.y + s.normal * sqrt(saturate(1 - dot(k, k)))); }
    }
}
#endif
