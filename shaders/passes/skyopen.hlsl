// Which part of the sky does every place see? One depth picture per frame, each time from another of 64 directions, and 64x32x64 cells around the camera that remember
// whether they were lit from there. What they keep is a straight line through these answers: its middle and its slope. Read with openness() in include/shadow.hlsl.
#include "include/shadow.hlsl"
struct Push { uint depth, view, outOpen, outAge; int3 origin; uint fresh; int3 before; uint pad; };
ConstantBuffer<Push> g : register(b0);
[numthreads(4, 4, 4)] void main(uint3 id : SV_DispatchThreadID) {
    const int3 c = g.origin + ((int3(id) - g.origin) & (OPEN_CELLS - 1)); const float3 p = (float3(c) + 0.5) * OPEN_CELL; RWTexture3D<float4> o = ResourceDescriptorHeap[g.outOpen]; RWTexture3D<uint> oA = ResourceDescriptorHeap[g.outAge];
    RWTexture3D<float4> oG = ResourceDescriptorHeap[g_frame.glowOut]; uint n = oA[id]; float4 v = o[id]; if (g.fresh || any(c < g.before) || any(c >= g.before + OPEN_CELLS)) { n = 0; v = 0; oG[id] = 0; } // the cells travel with the camera: this one shows another place now
    const ShadowView s = shadowView(g.view); const float3 q = mul(s.clip, float4(p, 1)).xyz, d = normalize(s.clip[2].xyz); if (max(abs(q.x), abs(q.y)) < 0.995) { Texture2D<float> t = ResourceDescriptorHeap[g.depth]; const float open = t.SampleLevel(s_point, q.xy * float2(0.5, -0.5) + 0.5, 0) <= q.z + 0.03 / s.info.y ? 1 : 0; n = min(n + 1, 64); v += (float4(d, 1) * open - v) / n; }
    o[id] = v; oA[id] = n;
}
