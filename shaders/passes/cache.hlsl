// Blends this frame's cache samples into the persistent radiance and evicts cells that were not touched for a while.
#include "include/cache.hlsl"
struct Push { uint counters, pad0, pad1, pad2; };
ConstantBuffer<Push> g : register(b0);
// w of a cell: 8 bits number of samples, 8 bits age, 8 bits the change of the lamps that it knows about, 8 bits which part of it is in the sun
[numthreads(256, 1, 1)] void main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x + id.y * 65536; if (i >= g_frame.cacheSize) return; RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; if (i % CACHE_BUCKET == 0) { const uint4 k0 = keys.Load4(i * 4), k1 = keys.Load4(i * 4 + 16); cn.InterlockedAdd(56, countbits((k0.x ? 1 : 0) | (k0.y ? 2 : 0) | (k0.z ? 4 : 0) | (k0.w ? 8 : 0) | (k1.x ? 16 : 0) | (k1.y ? 32 : 0) | (k1.z ? 64 : 0) | (k1.w ? 128 : 0))); if (all(k0 != 0) && all(k1 != 0)) cn.InterlockedAdd(60, CACHE_BUCKET); } /* how full it is, for the statistics */ if (keys.Load(i * 4) == 0) return;
    RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum], rad = ResourceDescriptorHeap[g_frame.cacheRadiance];
    uint4 a = acc[i]; const uint4 c = rad[i]; const bool stale = a.w & CACHE_STALE, hurry = a.w & CACHE_HURRY; const float lit = float(a.w >> 14 & CACHE_COUNT) / max(float(a.w & CACHE_COUNT), 1); float sun = float(c.w >> 24); a.w = min(a.w & CACHE_COUNT, CACHE_MOST); float3 r = asfloat(c.rgb); uint n = c.w & 255, age = (c.w >> 8) & 255; uint epoch = c.w >> 16 & 255; if (!isFinite3(r)) { r = 0; n = 0; }
    if (a.w > 0) {
        const float3 v = float3(a.xyz) / (float(a.w) * CACHE_SCALE * g_frame.exposure);
        // A lamp went on or off around here (RenderScene::watchLights): the average of hundreds of samples would take minutes to follow, because the cells also light each other.
        // Never guess that from the samples: where light comes through a small window most of them are dark, that looked like a lamp that went off, and closed rooms lost half of their light within a minute
        if (n == 0) epoch = g_frame.lightEpoch; else if (stale && epoch != g_frame.lightEpoch) { epoch = g_frame.lightEpoch; n = min(n, 2); } if (hurry) n = min(n, 9);
        sun = lit > 0 ? max(lerp(sun, lit * 255, min(float(a.w) / (min(n, 24) + a.w), 1)), 1) : floor(sun * (min(n, 24) / (min(n, 24) + a.w)));
        r = lerp(r, v, clamp((n < 64 && !hurry ? 4 : 2) * float(a.w) / float(n + a.w), 0.02, n < 8 ? 1 : 0.5)); /* more than the share of a plain average: the first samples were taken while everything around was still dark */ n = min(n + a.w, 255u); /* the weight must not pass 1: a surface right in front of the camera gets thousands of samples per cell, and the cell would swing further with every frame */ age = 0; acc[i] = 0;
    } else if (++age > 180) { keys.Store(i * 4, 0); rad[i] = 0; return; }
    rad[i] = uint4(asuint(r), n | (age << 8) | epoch << 16 | min(uint(sun + 0.5), 255) << 24);
}
