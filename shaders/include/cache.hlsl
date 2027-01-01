// World space radiance cache: a hash grid of irradiance (divided by pi) that turns one traced bounce into infinite bounces.
// Cells grow with the distance to the camera. Per frame samples are accumulated in fixed point and blended by passes/cache.hlsl.
#ifndef CORE_CACHE_HLSL
#define CORE_CACHE_HLSL
#include "include/common.hlsl"
#define CACHE_BUCKET 8
#define CACHE_SCALE 128.0 // of a value that is up to 8192 times as bright as white: the sky in a small window of a dark room. The dither of the samples makes up for the coarse steps
#define CACHE_LIMIT 8192.0
#define CACHE_MOST 1024u // samples of one frame that a cell adds up, more could overflow the 32 bits (8192 * 128 each)
// w of the samples of this frame: 14 bits number, 14 bits number of those in the sun, two flags
#define CACHE_COUNT 0x3FFFu
#define CACHE_STALE 0x80000000u // this cell is where a lamp has changed
#define CACHE_HURRY 0x40000000u // the light around here changes right now (gather.hlsl, compare)
#define CACHE_USED 0x20000000u // a ray has asked for it
#define CACHE_LEAVE 0xFFFFFFFFu // leaves, the air and curtains: passes/tend.hlsl does not know how to light them
static bool g_hurry = false;
bool inside(float3 p, float4 sphere) { return distance(p, sphere.xyz) < sphere.w; }
struct CacheKey { uint slot, check; float cell; };
float cacheCellSize(float3 p) { float d = distance(p, g_frame.cameraPos.xyz); return g_frame.cacheCell * exp2(floor(log2(max(d * 0.125, 1)))); }
CacheKey cacheKeyAt(float3 p, float cell, uint face) {
    CacheKey k; k.cell = cell; if (face < 6) p[face >> 1] += (face & 1 ? -0.173 : 0.173) * cell; /* walls and floors love round numbers: right on the border between two cells the last digit would decide, and half of the samples went to either */ const int3 c = int3(floor(p / cell));
    uint lod = asuint(k.cell) >> 20, h = pcg(uint(c.x) + pcg(uint(c.y) + pcg(uint(c.z) + pcg(face + lod * 7)))); k.slot = (h % (g_frame.cacheSize / CACHE_BUCKET)) * CACHE_BUCKET; k.check = max(pcg(h ^ uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u ^ face * 2654435761u), 1); return k;
}
uint cacheFace(float3 n) { const float3 a = abs(n); return a.x > a.y && a.x > a.z ? (n.x > 0 ? 0 : 1) : a.y > a.z ? (n.y > 0 ? 2 : 3) : (n.z > 0 ? 4 : 5); }
// n = 0: loose leaves. A forest of them would fill the whole table with one cell per direction, and their light evens out anyway
CacheKey cacheKey(float3 p, float3 n) {
    const bool loose = all(n == 0); return cacheKeyAt(p, cacheCellSize(p) * (loose ? 4 : 1), loose ? 6 : cacheFace(n));
}
// The air itself, for fog: how bright it is all around, one value for a wide piece of it. Under a roof the pieces are small and separate from those outside, so that no light leaks in
CacheKey cacheKeyAir(float3 p, bool roof) { return cacheKeyAt(p, cacheCellSize(p) * (roof ? 4 : 12), roof ? 8 : 7); }
// What the surfaces in a cell look like on average: albedo and what they emit. With it, blurred light needs no material shader where a ray ends.
// x: 10 bits per channel of the square root, 2 bits state (0 = not known, 1 = ask the material: smooth, metal or a lamp, 2 = good). y: shared exponent.
uint packGlow(float3 v) { v = clamp(v, 0, 65000); const float m = max(max3(v), 1e-6), e = clamp(ceil(log2(m)), -15, 16), k = 511 / exp2(e); const uint3 q = uint3(round(v * k)); return q.x | q.y << 9 | q.z << 18 | uint(e + 15) << 27; }
float3 unpackGlow(uint v) { return float3(v & 511, v >> 9 & 511, v >> 18 & 511) * (exp2(float(v >> 27) - 15) / 511); }
bool pieceColor(uint at, out float3 albedo, out float3 glow);
bool cacheColor(uint at, out float3 albedo, out float3 glow) { if (at >> 31) return pieceColor(at & 0x7FFFFFFF, albedo, glow); RWStructuredBuffer<uint2> col = ResourceDescriptorHeap[g_frame.cacheColors]; const uint2 v = col[at]; albedo = float3(v.x & 1023, v.x >> 10 & 1023, v.x >> 20 & 1023) / 1023; albedo *= albedo; glow = unpackGlow(v.y); return v.x >> 30 == 2; }
// The whole bucket at once: eight separate loads would each wait for the one before. 8 = not there
uint cacheFind(CacheKey k) { RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; const bool4 a = keys.Load4(k.slot * 4) == k.check, b = keys.Load4(k.slot * 4 + 16) == k.check; return any(a) ? (a.x ? 0 : a.y ? 1 : a.z ? 2 : 3) : any(b) ? (b.x ? 4 : b.y ? 5 : b.z ? 6 : 7) : 8; }
// The light of the sun on a surface in the open, irradiance / pi
float3 sunOn(float3 n) { return g_frame.sunColor.rgb * (saturate(dot(n, g_frame.sunDirection.xyz)) * INV_PI); }
// The irradiance / pi in a cell without the sun, w = confidence in samples. sun: which part of the cell is in the sun (loose leaves have it in their light already). The sun is apart because its shadows are sharp and
// a cell is not: a step behind the door it must be dark, and at once when the door closes. Where that is easy to see one more ray looks for the sun, only in cells that have seen it (path.hlsl)
// 8 bits: 0 = the sun was never seen there, 1 = it was, at times, 2 to 255 = the share. More than 0 therefore always says that a ray has to look. Spots of sun between leaves meet one ray in hundreds: a share that was
// rounded to 0 in the meantime would keep all others from looking, and a house in the woods lost half of its light that way
float cacheSun(uint w) { w >>= 24; return w ? max(float(w - 1) / 254, 1e-6) : 0; }
#include "include/pieces.hlsl"
float4 cacheCell(float3 p, float3 n, inout Rng rng, out uint at, out float sun) {
    if (g_frame.stored != NO_INDEX && any(n != 0)) { Piece q; const uint id = pieceNear(storedInfo(), p, n, float3(rng.white(), rng.white(), rng.white()), q); if (id) { at = PIECE_CELL | (id - 1); sun = q.sun; return float4((q.light + q.lamps) / LIGHT_SCALE, 255); } }
    float cell = cacheCellSize(p); float3 t, b; basis(any(n != 0) ? n : float3(0, 1, 0), t, b); const float3 jittered = p + (t * (rng.white() - 0.5) + b * (rng.white() - 0.5)) * cell * (any(n != 0) ? 1 : 2); // jitter hides the cell borders
    RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; float4 best = 0; at = 0; sun = 0;
    for (uint k = 0; k < 2; k++) { // next to edges and on curved surfaces the jittered point is in the air: then the cell itself counts. Also when the one next to it is far brighter, that is what lies behind the wall, or far darker: to take only those would lose light with every bounce
        CacheKey key = cacheKey(k ? jittered : p, n);
        const uint i = cacheFind(key); if (i < CACHE_BUCKET) { const uint4 v = rad[key.slot + i]; const float w = float(v.w & 255); const float3 c = asfloat(v.rgb); if (k == 0 ? w > 0 : w > 0 && (best.w < 8 ? w > best.w : w >= 8 && luminance(c) < 3 * luminance(best.rgb) + 1e-9 && luminance(best.rgb) < 3 * luminance(c) + 1e-9)) { if (k == 0 || best.w <= 0) sun = cacheSun(v.w); best = float4(c, w); at = key.slot + i; } }
    }
    return best;
}
float4 cacheLookup(float3 p, float3 n, inout Rng rng, out uint at) { float sun; float4 c = cacheCell(p, n, rng, at, sun); c.rgb += sun * sunOn(n); return c; } // all of it
float4 cacheAir(float3 p, bool roof, inout Rng rng) { // mean radiance from all directions, w = confidence
    RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; const float cell = cacheKeyAir(p, roof).cell;
    for (uint k = 0; k < 2; k++) { const CacheKey key = cacheKeyAir(k ? p : p + (float3(rng.white(), rng.white(), rng.white()) - 0.5) * cell, roof); const uint i = cacheFind(key); if (i < CACHE_BUCKET) { const uint4 v = rad[key.slot + i]; if ((v.w & 255) > 3) return float4(asfloat(v.rgb), v.w & 255); } } return 0;
}
// Half floats are precise enough for an average only when rounding goes both ways by chance: it learns in steps of a thousandth
uint halfNear(float v, float dice) { v = clamp(v, 0, 65000); uint h = f32tof16(v); float lo = f16tof32(h); if (lo > v && h > 0) { h--; lo = f16tof32(h); } const float hi = f16tof32(h + 1); return dice * (hi - lo) < v - lo ? h + 1 : h; }
uint2 packHalf4(float4 v, float4 dice) { return uint2(halfNear(v.r, dice.x) | halfNear(v.g, dice.y) << 16, halfNear(v.b, dice.z) | halfNear(v.a, dice.w) << 16); }
float4 unpackHalf4(uint2 v) { return float4(f16tof32(v.x & 0xFFFF), f16tof32(v.x >> 16), f16tof32(v.y & 0xFFFF), f16tof32(v.y >> 16)); }
// The same without any chance, evenly out of all cells around: for see-through surfaces, whose light no filter smooths afterwards. Neighbouring cells always differ a little, and one cell for itself would show as a square
float4 cacheSmooth(float3 p, float3 n) { // w = how sure it is, 0 to 1
    if (g_frame.stored != NO_INDEX) { float toward, detail; const float4 c = storedLight(storedInfo(), p, n, n, toward, detail, false, true); if (c.w > 0.5) return float4(c.rgb / LIGHT_SCALE, c.w); }
    RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; const float cell = cacheCellSize(p); const float3 a = abs(n); const uint m = a.x > a.y && a.x > a.z ? 0 : a.y > a.z ? 1 : 2; float3 main = 0, u = 0, v = 0; main[m] = 1; u[(m + 1) % 3] = 1; v[(m + 2) % 3] = 1; float3 sum = 0; float w = 0, all = 0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        const float2 to = (floor(float2(dot(p, u), dot(p, v)) / cell) + float2(x, y) + 0.5) * cell - float2(dot(p, u), dot(p, v)); float3 d = u * to.x + v * to.y; d -= main * (dot(d, n) / dot(main, n)); const float3 q = p + d; const CacheKey key = cacheKeyAt(q, cell, m * 2 + (n[m] > 0 ? 0 : 1)); const uint i = cacheFind(key); if (i >= CACHE_BUCKET) continue; // where the surface passes the middle of the next column, also when it leans
        const float k = sq(saturate(1 - dot(to, to) / sq(2.5 * cell))); const uint4 c = rad[key.slot + i]; const float s = k * min(float(c.w & 255), 32) / 32; sum += asfloat(c.rgb) * s; w += s; all += k;
    }
    return w > 0 ? float4(sum / w, saturate(2 * w / all)) : 0;
}
// Where does the light of a cell come from? It remembers one place that has sent some, the brighter the more often, and half of its rays go near there. A window at the end of a corridor or the gap below a door is met by one
// ray in a thousand otherwise: most cells then know nothing of it and a few think they are bright. What one cell has found its neighbours try as well, so it spreads over a whole wall within a few frames.
// The place should be the gap itself and not what lies behind it, which is somewhere else for every cell. A second ray a little to the side ends at the edge of the gap and tells how far
// away that is (passes/tend.hlsl).
// xyz: the place, w: how bright it is and how much of that has come lately, two half floats
uint4 cacheBeacon(float3 p, float3 n, float reach, inout Rng rng) { // of the cell at p or of one around it
    float3 t, b; basis(n, t, b); RWStructuredBuffer<uint4> all = ResourceDescriptorHeap[g_frame.cacheBeacons]; uint4 best = 0; float sum = 0; const float cell = cacheCellSize(p);
    for (uint k = 0; k < 2; k++) { const CacheKey key = cacheKey(p + (k ? (t * (rng.white() * 2 - 1) + b * (rng.white() * 2 - 1)) * cell * reach : 0), n); const uint i = cacheFind(key); if (i >= CACHE_BUCKET) continue; const uint4 v = all[key.slot + i]; const float w = f16tof32(v.w >> 16); if (w <= 0 || dot(asfloat(v.xyz) - p, n) <= 0) continue; sum += w; if (rng.white() * sum < w) best = v; }
    return best;
}
// Those of the cells around, for the rays that ask for the light of a cell. Light often comes from several places, all four sides of a door: with one beacon alone the others would be rare and very bright hits
#define BEACONS 12
static float4 g_beacon[BEACONS]; static uint g_beacons = 0; // direction and distance
void cacheBeacons(float3 p, float3 n, inout Rng rng) {
    float3 t, b; basis(n, t, b); RWStructuredBuffer<uint4> all = ResourceDescriptorHeap[g_frame.cacheBeacons]; const float cell = cacheCellSize(p); g_beacons = 0; const float turn = rng.white() * 2 * PI;
    for (uint k = 0; k < BEACONS; k++) { const float a = turn + k * 2.39996, r = k ? 0.8 + 0.25 * k : 0; const CacheKey key = cacheKey(p + (t * cos(a) + b * sin(a)) * cell * r, n); const uint i = cacheFind(key); if (i >= CACHE_BUCKET) continue; const uint4 v = all[key.slot + i]; if (!(v.w >> 16)) continue; const float3 to = asfloat(v.xyz) - p; if (dot(to, n) <= 0) continue; const float far = length(to); g_beacon[g_beacons++] = float4(to / max(far, 1e-6), far); }
}
static const float4 kCones = float4(0.9999254, 0.99905, 0.98481, 0.86603), kConeShare = float4(0.15, 0.3, 0.4, 0.15) / (2 * PI * (1 - kCones)); // 0.7, 2.5, 10 and 30 degrees, and how many of the rays go into each
float conePdf(float c) { return dot(float4(c + 1e-6 >= kCones), kConeShare); }
float beaconPdf(float3 d) { float sum = 0; for (uint k = 0; k < g_beacons; k++) sum += conePdf(dot(d, g_beacon[k].xyz)); return sum / max(g_beacons, 1); } // how likely beaconRay() is to choose this direction, per solid angle
float4 beaconRay(float2 u, inout Rng rng) { const float4 to = g_beacon[min(uint(rng.white() * g_beacons), g_beacons - 1)]; const float x = rng.white(), c = 1 - u.x * (1 - kCones[x < 0.15 ? 0 : x < 0.45 ? 1 : x < 0.85 ? 2 : 3]), s = sqrt(saturate(1 - c * c)); float3 t, b; basis(to.xyz, t, b); return float4(normalize(t * (s * cos(2 * PI * u.y)) + b * (s * sin(2 * PI * u.y)) + to.xyz * c), to.w); }
// A direction for a ray that asks how much light falls on a surface. weight: how much what it finds counts, never more than 2.5
float3 cacheAim(float3 n, float2 u, inout Rng rng, out float weight) {
    weight = 1; if (!g_beacons) return toWorld(cosineSample(u), n); const float3 d = rng.white() < 0.6 ? beaconRay(u, rng).xyz : toWorld(cosineSample(u), n);
    const float x = dot(d, n) * INV_PI; if (x <= 0) { weight = 0; return n; } weight = x / (0.4 * x + 0.6 * beaconPdf(d)); return d;
}
// One sample must not lift a cell far above everything it has seen: the beacons will show the way there, and then many of them bring a little each
float3 cacheCalm(float3 v, uint at) { RWStructuredBuffer<uint4> rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; const float n = float(rad[at].w & 255), most = 1000 * luminance(asfloat(rad[at].rgb)) + 0.1 / g_frame.exposure, l = luminance(v); return n > 96 && l > most ? v * (most / l) : v; }
bool cacheLearn(uint at, float share, float dice) { RWStructuredBuffer<uint4> all = ResourceDescriptorHeap[g_frame.cacheBeacons]; const uint w = all[at].w; const float sum = f16tof32(w >> 16) * 0.99 + share; all[at].w = (w & 0xFFFF) | f32tof16(min(sum, 60000)) << 16; return dice * sum < share; } // true: this is where most of the light has come from, remember it
void cachePlace(uint at, float3 place, float light) { RWStructuredBuffer<uint4> all = ResourceDescriptorHeap[g_frame.cacheBeacons]; all[at] = uint4(asuint(place), (all[at].w & 0xFFFF0000) | f32tof16(min(light, 60000))); }
float4 cacheLookup(float3 p, float3 n, inout Rng rng) { uint at; return cacheLookup(p, n, rng, at); }
bool pieceColor(uint at, out float3 albedo, out float3 glow) { RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[storedInfo().light]; const Piece q = unpackPiece(li[at]); albedo = q.albedo; glow = q.glow; return true; }
void cacheUsed(uint at) { if (at >> 31) return; RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum]; InterlockedOr(acc[at].w, CACHE_USED); }
void cacheAdd(uint at, float3 p, float3 value, bool inSun, float dither) { // one more sample for a cell
    RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum]; const uint3 v = uint3(min(value * g_frame.exposure, CACHE_LIMIT) * CACHE_SCALE + dither); uint count; InterlockedAdd(acc[at].w, inSun ? 0x4001 : 1, count); const uint flags = (inside(p, g_frame.lightStale) ? CACHE_STALE : 0) | (g_hurry ? CACHE_HURRY : 0); if (flags) InterlockedOr(acc[at].w, flags);
    if ((count & CACHE_COUNT) < CACHE_MOST) { InterlockedAdd(acc[at].x, v.x); InterlockedAdd(acc[at].y, v.y); InterlockedAdd(acc[at].z, v.z); }
}
void cacheInsert(float3 p, float3 n, float3 value, bool inSun, float3 albedo, float3 glow, bool plain, float dither, bool leave = false) {
    if (inside(p, g_frame.lightHold)) return; CacheKey k = cacheKey(p, n); RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum];
    for (uint i = 0; i < CACHE_BUCKET; i++) {
        uint prev; keys.InterlockedCompareExchange((k.slot + i) * 4, 0, k.check, prev);
        if (prev == 0 || prev == k.check) {
            RWStructuredBuffer<uint2> col = ResourceDescriptorHeap[g_frame.cacheColors]; float3 a, e; if (prev != 0 && cacheColor(k.slot + i, a, e)) { albedo = lerp(a, albedo, 0.1); glow = lerp(e, glow, 0.1); } const uint3 q = uint3(min(sqrt(saturate(albedo)) * 1023 + dither, 1023)); if (prev == 0 || plain || col[k.slot + i].x >> 30 != 1) col[k.slot + i] = uint2(q.x | q.y << 10 | q.z << 20 | (plain ? 2u : 1u) << 30, packGlow(glow));
            RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces]; places[k.slot + i] = uint4(asuint(p), leave || all(n == 0) ? CACHE_LEAVE : packSnorm16x2(octEncode(n)) & 0xFFFFFFFEu); InterlockedOr(acc[k.slot + i].w, CACHE_USED); cacheAdd(k.slot + i, p, value, inSun, dither); return; }
    }
}
void cacheAsk(float3 p, float3 n, float3 albedo) { // makes a cell without knowing its light yet, passes/tend.hlsl finds it out
    if (inside(p, g_frame.lightHold)) return; const CacheKey k = cacheKey(p, n); const uint f = cacheFind(k); if (f < CACHE_BUCKET) { cacheUsed(k.slot + f); return; } RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys];
    for (uint i = 0; i < CACHE_BUCKET; i++) { uint prev; keys.InterlockedCompareExchange((k.slot + i) * 4, 0, k.check, prev); if (prev != 0 && prev != k.check) continue; if (prev == 0) { RWStructuredBuffer<uint2> col = ResourceDescriptorHeap[g_frame.cacheColors]; RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces]; const uint3 q = uint3(sqrt(saturate(albedo)) * 1023); col[k.slot + i] = uint2(q.x | q.y << 10 | q.z << 20 | 1u << 30, 0); places[k.slot + i] = uint4(asuint(p), packSnorm16x2(octEncode(n)) & 0xFFFFFFFEu); } cacheUsed(k.slot + i); return; }
}
void cacheInsertAir(float3 p, bool roof, float3 value, float dither) {
    if (inside(p, g_frame.lightHold)) return; const CacheKey k = cacheKeyAir(p, roof); RWByteAddressBuffer keys = ResourceDescriptorHeap[g_frame.cacheKeys]; RWStructuredBuffer<uint4> acc = ResourceDescriptorHeap[g_frame.cacheAccum];
    for (uint i = 0; i < CACHE_BUCKET; i++) { uint prev; keys.InterlockedCompareExchange((k.slot + i) * 4, 0, k.check, prev); if (prev == 0 || prev == k.check) { if (prev == 0) { RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces]; places[k.slot + i] = CACHE_LEAVE; } const uint3 v = uint3(min(value * g_frame.exposure, CACHE_LIMIT) * CACHE_SCALE + dither); uint count; InterlockedAdd(acc[k.slot + i].w, 1, count); if (inside(p, g_frame.lightStale)) InterlockedOr(acc[k.slot + i].w, CACHE_STALE); if ((count & CACHE_COUNT) < CACHE_MOST) { InterlockedAdd(acc[k.slot + i].x, v.x); InterlockedAdd(acc[k.slot + i].y, v.y); InterlockedAdd(acc[k.slot + i].z, v.z); } return; } }
}
#endif
