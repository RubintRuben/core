// Blends this frame's cache samples into the persistent radiance and evicts cells that were not touched for a while.
#include "include/cache.hlsl"
struct Push { uint counters, list, state, pad; };
ConstantBuffer<Push> g : register(b0);
// w of a cell: 8 bits number of samples, 8 bits age, 8 bits the change of the lamps that it knows about, 8 bits which part of it is in the sun
[numthreads(256, 1, 1)] void main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x + id.y * 65536; if (i >= g_frame.cacheSize) return; RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; if (i % CACHE_BUCKET == 0) { const uint4 k0 = keys.Load4(i * 4), k1 = keys.Load4(i * 4 + 16); cn.InterlockedAdd(56, countbits((k0.x ? 1 : 0) | (k0.y ? 2 : 0) | (k0.z ? 4 : 0) | (k0.w ? 8 : 0) | (k1.x ? 16 : 0) | (k1.y ? 32 : 0) | (k1.z ? 64 : 0) | (k1.w ? 128 : 0))); if (all(k0 != 0) && all(k1 != 0)) cn.InterlockedAdd(60, CACHE_BUCKET); } /* how full it is, for the statistics */ if (keys.Load(i * 4) == 0) return;
    RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum], rad = ResourceDescriptorHeap[g_frame.cacheRadiance];
    uint4 a = acc[i]; const uint4 c = rad[i]; const bool used = a.w != 0, stale = a.w & CACHE_STALE, hurry = a.w & CACHE_HURRY; const float lit = float(a.w >> 14 & CACHE_COUNT) / max(float(a.w & CACHE_COUNT), 1); float sun = max(float(c.w >> 24) - 1, 0); uint inherited = 0; const bool asked = a.w & CACHE_USED; a.w = min(a.w & CACHE_COUNT, CACHE_MOST); float3 r = asfloat(c.rgb); uint n = c.w & 255, age = (c.w >> 8) & 255; uint epoch = c.w >> 16 & 255; if (!isFinite3(r)) { r = 0; n = 0; }
    // Cells get smaller as the camera comes closer. The new ones go on with the light of the ones that were there before: started from nothing, a corridor changed its light with every step
    if (n == 0) { RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces]; const uint4 v = places[i]; if (v.w != CACHE_LEAVE && any(v.xyz != 0)) {
        const float3 P = asfloat(v.xyz), N = octDecode(unpackSnorm16x2(v.w)); const float now = cacheCellSize(P); float4 sum = 0; float sunny = 0; bool found = false;
        for (uint k = 0; k < 2 && !found; k++) { const CacheKey q = cacheKeyAt(P, k ? now * 0.5 : now * 2, cacheFace(N)); const uint f = cacheFind(q); if (f >= CACHE_BUCKET) continue; const uint4 o = rad[q.slot + f]; if ((o.w & 255) < 8 || (o.w >> 16 & 255) != g_frame.lightEpoch) continue; found = true; r = asfloat(o.rgb); n = min(o.w & 255, 24u); epoch = o.w >> 16 & 255; sun = max(float(o.w >> 24) - 1, 0); inherited = o.w >> 24; if (!isFinite3(r)) { r = 0; n = 0; } }
    } }
    if (a.w > 0) {
        const float3 v = float3(a.xyz) / (float(a.w) * CACHE_SCALE * g_frame.exposure);
        // A lamp went on or off around here (RenderScene::watchLights): the average of hundreds of samples would take minutes to follow, because the cells also light each other.
        // Never guess that from the samples: where light comes through a small window most of them are dark, that looked like a lamp that went off, and closed rooms lost half of their light within a minute
        if (n == 0) epoch = g_frame.lightEpoch; else if (stale && epoch != g_frame.lightEpoch) { epoch = g_frame.lightEpoch; n = min(n, 2); } if (hurry) n = min(n, 9);
        sun = lerp(sun, lit * 254, float(a.w) / (min(n, 24) + a.w)); /* rounded up or down by chance, always down would lose light */
        const float share = clamp(2 * float(a.w) / float(n + a.w), hurry || stale ? 0.02 : 0.004, n < 8 ? 1 : 0.5); r = lerp(r, v, share); /* more than the share of a plain average: the first samples were taken while everything around was still dark */ n = min(n + min(a.w, 2u), 255u); /* the weight must not pass 1: a surface right in front of the camera gets thousands of samples per cell, and the cell would swing further with every frame */ 
    }
    if (used) acc[i] = 0; RWStructuredBuffer<uint4> where = ResourceDescriptorHeap[g_frame.cachePlaces]; if (asked) age = 0; else if ((where[i].w == CACHE_LEAVE || (i + g_frame.frameIndex) % 8 == 0 || (age > 11 && all(keys.Load4((i & ~7u) * 4) != 0) && all(keys.Load4((i & ~7u) * 4 + 16) != 0))) && ++age > 180) { /* solid ones for 24 seconds, as long as there is room: who comes back into a room finds its light as it was */ keys.Store(i * 4, 0); rad[i] = 0; RWStructuredBuffer<uint> pages = ResourceDescriptorHeap[g_frame.albumOf]; pages[i] = 0; RWStructuredBuffer<uint4> beacons = ResourceDescriptorHeap[g_frame.cacheBeacons]; beacons[i] = 0; return; }
    { // who needs a ray most? Cells that know little and have been asked for lately
        RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces]; if (age < 12 && places[i].w != CACHE_LEAVE) {
            RWByteAddressBuffer st = ResourceDescriptorHeap[g.state]; const uint need = (hurry ? 16 : n < 24 ? 32 : n < 96 ? 12 : n < 250 ? 4 : 1) * (asked ? 4 : 1); /* what the picture asks for all the time comes first, the wood outside the window last */ const uint needs = WaveActiveSum(need); if (WaveIsFirstLane()) st.InterlockedAdd(TEND_NEED, needs); /* all cells at once would queue up for this one number */ const float all = float(st.Load(TEND_LAST_NEED)), chance = float(need) * clamp(all / 32, TEND_MOST / 4, float(st.Load(TEND_BUDGET))) / max(all, 1);
            if (float(pcg(i ^ pcg(g_frame.frameIndex))) / 4294967296.0 < chance) { uint at; st.InterlockedAdd(TEND_FOUND, 1, at); if (at < TEND_MOST) { RWStructuredBuffer<uint> list = ResourceDescriptorHeap[g.list]; list[at] = i; } }
        }
    }
    rad[i] = uint4(asuint(r), n | (age << 8) | epoch << 16 | (c.w >> 24 || inherited || lit > 0 ? 1 + min(uint(sun + float(pcg(i * 7 ^ pcg(g_frame.frameIndex + 77)) >> 8) / 16777216.0), 254) : 0) << 24);
}
