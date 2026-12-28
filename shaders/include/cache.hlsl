// World space radiance cache: a hash grid of irradiance (divided by pi) that turns one traced bounce into infinite bounces.
// Cells grow with the distance to the camera. Per frame samples are accumulated in fixed point and blended by passes/cache.hlsl.
#ifndef CORE_CACHE_HLSL
#define CORE_CACHE_HLSL
#include "include/common.hlsl"
#define CACHE_BUCKET 8
#define CACHE_SCALE 128.0 // of a value that is up to 8192 times as bright as white: the sky in a small window of a dark room. The dither of the samples makes up for the coarse steps
#define CACHE_LIMIT 8192.0
#define CACHE_MOST 1024u // samples of one frame that a cell adds up, more could overflow the 32 bits (8192 * 128 each)
#define CACHE_STALE 0x80000000u // this cell is where a lamp has changed
bool inside(float3 p, float4 sphere) { return distance(p, sphere.xyz) < sphere.w; }
struct CacheKey { uint slot, check; float cell; };
float cacheCellSize(float3 p) { float d = distance(p, g_frame.cameraPos.xyz); return g_frame.cacheCell * exp2(floor(log2(max(d * 0.125, 1)))); }
CacheKey cacheKeyAt(float3 p, float cell, uint face) {
    CacheKey k; k.cell = cell; const int3 c = int3(floor(p / cell));
    uint lod = asuint(k.cell) >> 20, h = pcg(uint(c.x) + pcg(uint(c.y) + pcg(uint(c.z) + pcg(face + lod * 7)))); k.slot = (h % (g_frame.cacheSize / CACHE_BUCKET)) * CACHE_BUCKET; k.check = max(pcg(h ^ uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u ^ face * 2654435761u), 1); return k;
}
// n = 0: loose leaves. A forest of them would fill the whole table with one cell per direction, and their light evens out anyway
CacheKey cacheKey(float3 p, float3 n) {
    const bool loose = all(n == 0); float3 a = abs(n); return cacheKeyAt(p, cacheCellSize(p) * (loose ? 4 : 1), loose ? 6 : a.x > a.y && a.x > a.z ? (n.x > 0 ? 0 : 1) : a.y > a.z ? (n.y > 0 ? 2 : 3) : (n.z > 0 ? 4 : 5));
}
// The air itself, for fog: how bright it is all around, one value for a wide piece of it. Under a roof the pieces are small and separate from those outside, so that no light leaks in
CacheKey cacheKeyAir(float3 p, bool roof) { return cacheKeyAt(p, cacheCellSize(p) * (roof ? 4 : 12), roof ? 8 : 7); }
// What the surfaces in a cell look like on average: albedo and what they emit. With it, blurred light needs no material shader where a ray ends.
// x: 10 bits per channel of the square root, 2 bits state (0 = not known, 1 = ask the material: smooth, metal or a lamp, 2 = good). y: shared exponent.
uint packGlow(float3 v) { v = clamp(v, 0, 65000); const float m = max(max3(v), 1e-6), e = clamp(ceil(log2(m)), -15, 16), k = 511 / exp2(e); const uint3 q = uint3(round(v * k)); return q.x | q.y << 9 | q.z << 18 | uint(e + 15) << 27; }
float3 unpackGlow(uint v) { return float3(v & 511, v >> 9 & 511, v >> 18 & 511) * (exp2(float(v >> 27) - 15) / 511); }
bool cacheColor(uint at, out float3 albedo, out float3 glow) { RWStructuredBuffer<uint2> col = ResourceDescriptorHeap[g_frame.cacheColors]; const uint2 v = col[at]; albedo = float3(v.x & 1023, v.x >> 10 & 1023, v.x >> 20 & 1023) / 1023; albedo *= albedo; glow = unpackGlow(v.y); return v.x >> 30 == 2; }
// The whole bucket at once: eight separate loads would each wait for the one before. 8 = not there
uint cacheFind(CacheKey k) { RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; const bool4 a = keys.Load4(k.slot * 4) == k.check, b = keys.Load4(k.slot * 4 + 16) == k.check; return any(a) ? (a.x ? 0 : a.y ? 1 : a.z ? 2 : 3) : any(b) ? (b.x ? 4 : b.y ? 5 : b.z ? 6 : 7) : 8; }
// Returns irradiance / pi, w = confidence in samples
float4 cacheLookup(float3 p, float3 n, inout Rng rng, out uint at) {
    float cell = cacheCellSize(p); float3 t, b; basis(any(n != 0) ? n : float3(0, 1, 0), t, b); const float3 jittered = p + (t * (rng.white() - 0.5) + b * (rng.white() - 0.5)) * cell * (any(n != 0) ? 1 : 2); // jitter hides the cell borders
    RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; float4 best = 0; at = 0;
    for (uint k = 0; k < 2 && best.w < 8; k++) { // next to edges and on curved surfaces the jittered point is in the air: use the cell itself
        CacheKey key = cacheKey(k ? p : jittered, n);
        const uint i = cacheFind(key); if (i < CACHE_BUCKET) { const uint4 v = rad[key.slot + i]; if (float(v.w & 255) > best.w) { best = float4(asfloat(v.rgb), v.w & 255); at = key.slot + i; } }
    }
    return best;
}
float4 cacheAir(float3 p, bool roof, inout Rng rng) { // mean radiance from all directions, w = confidence
    RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; const float cell = cacheKeyAir(p, roof).cell;
    for (uint k = 0; k < 2; k++) { const CacheKey key = cacheKeyAir(k ? p : p + (float3(rng.white(), rng.white(), rng.white()) - 0.5) * cell, roof); const uint i = cacheFind(key); if (i < CACHE_BUCKET) { const uint4 v = rad[key.slot + i]; if ((v.w & 255) > 3) return float4(asfloat(v.rgb), v.w & 255); } } return 0;
}
float4 cacheLookup(float3 p, float3 n, inout Rng rng) { uint at; return cacheLookup(p, n, rng, at); }
void cacheInsert(float3 p, float3 n, float3 value, float3 albedo, float3 glow, bool plain, float dither) {
    if (inside(p, g_frame.lightHold)) return; CacheKey k = cacheKey(p, n); RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum];
    for (uint i = 0; i < CACHE_BUCKET; i++) {
        uint prev; keys.InterlockedCompareExchange((k.slot + i) * 4, 0, k.check, prev);
        if (prev == 0 || prev == k.check) {
            RWStructuredBuffer<uint2> col = ResourceDescriptorHeap[g_frame.cacheColors]; float3 a, e; if (prev != 0 && cacheColor(k.slot + i, a, e)) { albedo = lerp(a, albedo, 0.1); glow = lerp(e, glow, 0.1); } const uint3 q = uint3(min(sqrt(saturate(albedo)) * 1023 + dither, 1023)); if (prev == 0 || plain || col[k.slot + i].x >> 30 != 1) col[k.slot + i] = uint2(q.x | q.y << 10 | q.z << 20 | (plain ? 2u : 1u) << 30, packGlow(glow));
            uint3 v = uint3(min(value * g_frame.exposure, CACHE_LIMIT) * CACHE_SCALE + dither); uint count; InterlockedAdd(acc[k.slot + i].w, 1, count); if (inside(p, g_frame.lightStale)) InterlockedOr(acc[k.slot + i].w, CACHE_STALE); if ((count & ~CACHE_STALE) < CACHE_MOST) { InterlockedAdd(acc[k.slot + i].x, v.x); InterlockedAdd(acc[k.slot + i].y, v.y); InterlockedAdd(acc[k.slot + i].z, v.z); } return; }
    }
}
void cacheInsertAir(float3 p, bool roof, float3 value, float dither) {
    if (inside(p, g_frame.lightHold)) return; const CacheKey k = cacheKeyAir(p, roof); RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum];
    for (uint i = 0; i < CACHE_BUCKET; i++) { uint prev; keys.InterlockedCompareExchange((k.slot + i) * 4, 0, k.check, prev); if (prev == 0 || prev == k.check) { const uint3 v = uint3(min(value * g_frame.exposure, CACHE_LIMIT) * CACHE_SCALE + dither); uint count; InterlockedAdd(acc[k.slot + i].w, 1, count); if (inside(p, g_frame.lightStale)) InterlockedOr(acc[k.slot + i].w, CACHE_STALE); if ((count & ~CACHE_STALE) < CACHE_MOST) { InterlockedAdd(acc[k.slot + i].x, v.x); InterlockedAdd(acc[k.slot + i].y, v.y); InterlockedAdd(acc[k.slot + i].z, v.z); } return; } }
}
#endif
