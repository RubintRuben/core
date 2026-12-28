// DLSS smears the sky: Ray Reconstruction leaves blotches and Super Resolution thin trails of moving edges. The sky is analytic, so it is written again at display resolution.
#include "include/sky.hlsl"
struct Push { uint depth, output, mask; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    float2 dsz = float2(g_frame.displayW, g_frame.displayH), rsz = float2(g_frame.renderW, g_frame.renderH); if (any(px >= uint2(dsz))) return;
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; float2 uv = (px + 0.5) / dsz; int2 c = int2(floor(uv * rsz + float2(g_frame.jitterX, g_frame.jitterY))), hi = int2(rsz) - 1;
    // Only well away from everything: near leaves and branches the picture is made of both, and what counts as sky there changes with the jitter of every frame. Overwriting it makes white dots that dance along the trees
    if (dT[clamp(c, 0, hi)] > 0) return; float near = 5; for (int y = -3; y <= 3; y += 2) for (int x = -3; x <= 3; x += 2) if (any(dT.GatherRed(s_clamp, (float2(c) + float2(x, y) + 0.5) / rsz) > 0)) near = min(near, length(float2(x, y))); if (near < 3) return;
    if (g.mask != NO_INDEX) { Texture2D<float> m = ResourceDescriptorHeap[g.mask]; for (int k = 0; k < 9; k++) if (m[clamp(c + int2(k % 3, k / 3) - 1, 0, hi)] > 0) return; } // particles in front of the sky
    const float w = near < 4 ? 0.5 : 1;
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; o[px] = float4(lerp(o[px].rgb, min(skyBackground(normalize(primaryRay(uv))) * g_frame.exposure, 60000), w), 1);
}
