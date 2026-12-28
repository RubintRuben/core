// Blends this frame's cache samples into the persistent radiance and evicts cells that were not touched for a while.
#include "include/cache.hlsl"
// w of a cell: 8 bits number of samples, 8 bits age, 16 bits brightness of the last few samples
[numthreads(256, 1, 1)] void main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x + id.y * 65536; if (i >= g_frame.cacheSize) return; RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; if (keys.Load(i * 4) == 0) return;
    RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum], rad = ResourceDescriptorHeap[g_frame.cacheRadiance];
    uint4 a = acc[i]; const uint4 c = rad[i]; a.w = min(a.w, CACHE_MOST); float3 r = asfloat(c.rgb); uint n = c.w & 255, age = (c.w >> 8) & 255; float recent = f16tof32(c.w >> 16); if (!isFinite3(r)) { r = 0; n = 0; }
    if (a.w > 0) {
        const float3 v = float3(a.xyz) / (float(a.w) * CACHE_SCALE * g_frame.exposure); const float l = luminance(v), seen = 0.002 / g_frame.exposure;
        recent = n == 0 ? l : lerp(recent, l, float(a.w) / float(a.w + 16)); const float old = luminance(r);
        // A light went on or off: the average of hundreds of samples would take minutes to follow, because the cells also light each other
        if (n > 16 && max(old, recent) > seen) { if (recent < old * 0.12) { r *= 0.5; n = 24; } else if (recent > old * 8) n = 16; else if (recent < old * 0.5) n = min(n, 40); }
        r = lerp(r, v, clamp(2 * float(a.w) / float(n + a.w), 0.02, 1)); /* twice the share of a plain average: the first samples were taken while everything around was still dark */ n = min(n + a.w, 255u); /* the weight must not pass 1: a surface right in front of the camera gets thousands of samples per cell, and the cell would swing further with every frame */ age = 0; acc[i] = 0;
    } else if (++age > 180) { keys.Store(i * 4, 0); rad[i] = 0; return; }
    rad[i] = uint4(asuint(r), n | (age << 8) | (f32tof16(min(recent, 60000)) << 16));
}
