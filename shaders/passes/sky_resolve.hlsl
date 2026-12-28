// DLSS smears the sky: Ray Reconstruction leaves blotches and Super Resolution thin trails of moving edges. The sky is analytic, so it is written again at display resolution.
#include "include/sky.hlsl"
struct Push { uint depth, output, mask; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    float2 dsz = float2(g_frame.displayW, g_frame.displayH), rsz = float2(g_frame.renderW, g_frame.renderH); if (any(px >= uint2(dsz))) return;
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; float2 uv = (px + 0.5) / dsz; int2 c = int2(floor(uv * rsz + float2(g_frame.jitterX, g_frame.jitterY))), hi = int2(rsz) - 1;
    if (dT[clamp(c, 0, hi)] > 0) return; uint n = 0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) n += dT[clamp(c + int2(x, y), 0, hi)] <= 0;
    if (g.mask != NO_INDEX) { Texture2D<float> m = ResourceDescriptorHeap[g.mask]; for (int k = 0; k < 9; k++) if (m[clamp(c + int2(k % 3, k / 3) - 1, 0, hi)] > 0) return; } // particles in front of the sky
    float w = saturate((n - 15.0) / 10); if (w <= 0) return; // silhouettes keep the anti-aliased result
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; o[px] = float4(lerp(o[px].rgb, min(skyBackground(normalize(primaryRay(uv))) * g_frame.exposure, 60000), w), 1);
}
