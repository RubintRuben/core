// Looks after the radiance cache. The rays of the picture go where light was seen before, so they leave cells alone that have not met any yet: a room with a small window stayed too dark for many seconds, and
// everything the camera turned to started dark and then slowly cleared up. Here a fixed number of rays per frame goes to the cells that know least, whatever they have seen so far, evenly into all directions.
// cache.hlsl (main) writes the list for the next frame -> count (groups to start) -> tend
#include "include/path.hlsl"
#include "include/album.hlsl"
struct Push { uint list, state, args, most; };
ConstantBuffer<Push> g : register(b0);
#define TEND_GROUP 64

[numthreads(1, 1, 1)] void count() {
    RWByteAddressBuffer st = ResourceDescriptorHeap[g.state]; const uint n = min(st.Load(TEND_FOUND), TEND_MOST); st.Store4(0, uint4((n + TEND_GROUP - 1) / TEND_GROUP, 1, 1, n)); const float need = float(st.Load(TEND_NEED)), usual = asfloat(st.Load(TEND_USUAL)); st.Store(TEND_LAST_NEED, uint(need));
    // Everything at once when there is more to do than usual: a new room, a new scene. Leaves in the wind open new cells all the time, that never ends and the full number of rays would be wasted on it
    st.Store(TEND_USUAL, asuint(usual + (need - usual) / (need > usual ? 400 : 60))); st.Store(TEND_BUDGET, uint(lerp(g.most / 3, g.most, saturate((need / max(usual, 1) - 1.15) * 3)))); st.Store(TEND_NEED, 0); st.Store(TEND_FOUND, 0); st.Store3(TEND_FETCH, uint3(0, 1, 1));
    const float pages = float(st.Load(TEND_WANTED)), often = asfloat(st.Load(TEND_WANTED_USUAL)); st.Store(TEND_WANTED_USUAL, asuint(often + (pages - often) / (pages > often ? 300 : 60))); st.Store(TEND_PAGES, uint(lerp(ALBUM_FETCH * 3 / 8, ALBUM_FETCH, saturate((pages / max(often, 8) - 1.15) * 3)))); st.Store(TEND_WANTED, 0);
}
[numthreads(TEND_GROUP, 1, 1)] void tend(uint3 id : SV_DispatchThreadID) {
    ByteAddressBuffer st = ResourceDescriptorHeap[g.args]; if (id.x >= st.Load(12)) return; RWStructuredBuffer<uint> list = ResourceDescriptorHeap[g.list]; const uint i = list[id.x]; RWStructuredBuffer<uint4> places = ResourceDescriptorHeap[g_frame.cachePlaces], rad = ResourceDescriptorHeap[g_frame.cacheRadiance]; const uint4 v = places[i]; if (v.w == CACHE_LEAVE) return;
    const float3 P = asfloat(v.xyz), N = octDecode(unpackSnorm16x2(v.w)); if (inside(P, g_frame.lightHold)) return; Rng rng = makeRngWhite(uint2(i & 1023, i >> 10), g_frame.frameIndex, 91);
    const uint n = rad[i].w & 255, h = pcg(i), k = n < 255 ? n : 255 + (g_frame.frameIndex & 1023); const float2 u = frac(float2(h & 0xFFFF, h >> 16) / 65536 + float(k) * float2(0.75487766625, 0.56984029100)); // one after the other fills the gaps the earlier ones have left
    float3 sun; float3 e = directIrradiance(P, N, N, rng, false, sun); Path p; p.origin = offsetRay(P, N); float weight; cacheBeacons(P, N, rng); p.dir = cacheAim(N, u, rng, weight); p.T = 1; p.cone = 0; p.spread = 0.1; p.stage = STAGE_LAST; p.inside = false; p.smooth = false; float t = 0; float3 bounce = weight > 0 ? tracePath(p, 15, rng, t) : 0; const float light = luminance(bounce) * g_frame.exposure; bounce *= weight; if (cacheLearn(i, light * weight, rng.white())) {
        float3 a, b; basis(p.dir, a, b); const float turn = 2 * PI * rng.white(), off = lerp(0.005, 0.06, sq(rng.white())); const Hit edge = traceClosest(offsetRay(P, N), normalize(p.dir + (a * cos(turn) + b * sin(turn)) * off), FLT_BIG, rng.white(), RAYMASK_SCATTER);
        cachePlace(i, P + p.dir * (edge.valid && edge.t < 0.95 * t ? edge.t : min(t, 1000)), light);
    }
    bounce = cacheCalm(bounce, i); e += bounce;
    cacheAdd(i, P, e, any(sun > 0), rng.white());
}
// Looks around from the camera, also where it does not look: the cells of the whole room are kept up to date, so that the light is ready when the camera turns. Those whose page of the album is missing or old go on the
// list for `fetch` (gather.hlsl)
[numthreads(TEND_GROUP, 1, 1)] void around(uint3 id : SV_DispatchThreadID) {
    Rng rng = makeRng(uint2(id.x, 7), g_frame.frameIndex, 97); const float z = 1 - 2 * (float(id.x) + rng.white()) / 1024, a = 2 * PI * rng.white(), r = sqrt(saturate(1 - z * z)); const float3 d = float3(r * cos(a), z, r * sin(a));
    const Hit h = traceClosest(g_frame.cameraPos.xyz, d, FLT_BIG, rng.white(), RAYMASK_SCATTER); if (!h.valid || h.t > 60) return; const Surface s = surfaceFromHit(h.instance, h.geometry, h.prim, h.bary, d, 0.05 * h.t); if (s.flags & (MAT_TRANSMISSIVE | MAT_UNLIT | SURF_LOOSE)) return;
    { // and on from there, into the rooms next door: they are ready before anybody walks in
        const float3 d2 = toWorld(cosineSample(float2(rng.white(), rng.white())), s.geoNormal); const Hit h2 = traceClosest(offsetRay(s.position, s.geoNormal), d2, FLT_BIG, rng.white(), RAYMASK_SCATTER); if (h2.valid && h2.t < 40) { const Surface q = surfaceFromHit(h2.instance, h2.geometry, h2.prim, h2.bary, d2, 0.05 * h2.t); if (!(q.flags & (MAT_TRANSMISSIVE | MAT_UNLIT | SURF_LOOSE))) cacheAsk(q.position, q.geoNormal, q.diffuseAlbedo()); }
    }
    cacheAsk(s.position, s.geoNormal, s.diffuseAlbedo()); const CacheKey k = cacheKey(s.position, s.geoNormal); const uint f = cacheFind(k); if (f >= CACHE_BUCKET) return;
    RWStructuredBuffer<AlbumPage> album = ResourceDescriptorHeap[g_frame.album]; const uint page = pageOf(k.slot + f), count = page == NO_INDEX ? 0 : album[page].count & 255, old = page == NO_INDEX ? 0 : g_frame.frameIndex - album[page].stamp;
    if (!(count == 0 || old > (count < 4 ? 4 : count < 24 ? 24 : 240))) return; RWByteAddressBuffer st = ResourceDescriptorHeap[g.state]; uint at; st.InterlockedAdd(TEND_WANTED, 1, at); const uint most = min(st.Load(TEND_PAGES), g.most < TEND_MOST ? ALBUM_FETCH / 4 : ALBUM_FETCH); st.InterlockedAdd(TEND_FETCH, 1, at); if (at >= most) { st.InterlockedMin(TEND_FETCH, most, at); return; } RWStructuredBuffer<uint> list = ResourceDescriptorHeap[g.list]; list[at] = k.slot + f;
}
