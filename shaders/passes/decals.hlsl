// Which decals can touch which 32x32 pixel tile: one bit per decal.
#include "include/common.hlsl"
struct Push { uint output, tilesX, tilesY; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 t : SV_DispatchThreadID) {
    if (t.x >= g.tilesX || t.y >= g.tilesY) return; RWStructuredBuffer<uint> o = ResourceDescriptorHeap[g.output]; StructuredBuffer<Decal> ds = ResourceDescriptorHeap[g_frame.decals]; const uint at = (t.y * g.tilesX + t.x) * DECAL_WORDS; uint bits[DECAL_WORDS]; uint i; for (i = 0; i < DECAL_WORDS; i++) bits[i] = 0;
    const float2 lo = (float2(t) * 32 - 1) * float2(g_frame.invRenderW, g_frame.invRenderH), hi = (float2(t + 1) * 32 + 1) * float2(g_frame.invRenderW, g_frame.invRenderH); const float3 a = primaryRay(lo), b = primaryRay(float2(hi.x, lo.y)), c = primaryRay(hi), d = primaryRay(float2(lo.x, hi.y)), n[4] = {normalize(cross(b, a)), normalize(cross(c, b)), normalize(cross(d, c)), normalize(cross(a, d))}; const float s = dot(n[0], a + c) < 0 ? -1 : 1;
    for (i = 0; i < g_frame.decalCount; i++) { const float3 q = ds[i].bounds.xyz - g_frame.cameraPos.xyz; bool seen = true; for (uint k = 0; k < 4; k++) seen = seen && dot(n[k], q) * s > -ds[i].bounds.w; if (seen) bits[i >> 5] |= 1u << (i & 31); }
    for (i = 0; i < DECAL_WORDS; i++) o[at + i] = bits[i];
}
