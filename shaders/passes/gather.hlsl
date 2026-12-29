// Light that other surfaces and the sky send, gathered by probes on the screen. One path per pixel is far too few for smooth walls: what a filter
// makes of its noise are blotches. A probe for every 8x8 pixels looks into all directions instead, sends its rays where the light came from before, remembers
// what it saw, and compares it with its neighbours direction by direction. A pixel then reads the probes around it with its own normal. Order of the passes:
// place -> aim -> trace -> blend -> filter (twice) -> integrate -> apply
#include "include/path.hlsl"
struct Push { uint depth, normal, material, motion, probes, prevProbes, link, radiance; uint prevRadiance, counts, prevCounts, filtered, aims, hits, outA, outB; uint histA, histB, prevDepth, prevNormal, tilesX, tilesY, rays, jitter; uint prevJitter, step, lobe, peaks, prevPeaks, guide, prevHits; uint calm, prevCalm, prevPairs; };
ConstantBuffer<Push> g : register(b0);
#define TILE 8        // pixels between two probes
#define SIDE 8        // a probe sees 8x8 directions
#define KEEP (o.loose ? 24.0 : 12.0) // frames that a probe remembers while the light stays the same. Leaves move and hide each other: even longer
#define REPEAT 64u    // set in the direction of a ray: it does once more what a ray of the last frame did, see `compare`
struct Probe { float3 p, n; uint2 at; bool loose, valid; };
uint4 packProbe(float3 p, float3 n, uint2 at, bool loose) { const uint2 o = uint2(round((octEncode(n) * 0.5 + 0.5) * 4095)); return uint4(asuint(p), o.x | o.y << 12 | at.x << 24 | at.y << 27 | (loose ? 1u << 30 : 0) | 1u << 31); }
Probe unpackProbe(uint4 v) { Probe o; o.p = asfloat(v.xyz); o.n = octDecode(float2(v.w & 4095, v.w >> 12 & 4095) / 2047.5 - 1); o.at = uint2(v.w >> 24 & 7, v.w >> 27 & 7); o.loose = v.w >> 30 & 1; o.valid = v.w >> 31; return o; }
#define BORROWED 0x80000000u // this place was not in the picture before: it starts with what the nearest probe knew
uint2 linked(uint v) { return uint2(v & 0xFFFF, v >> 16 & 0x7FFF); }
uint2 jitterOf(uint v) { return uint2(v & 7, v >> 3 & 7); }
float spacing(float3 p) { return max(distance(p, g_frame.cameraPos.xyz), 0.1) * g_frame.pixelSpread * TILE; } // metres between two probes
float3 texelDir(float2 t) { return octDecode(t * (2.0 / SIDE) - 1); }
float texelSize(float2 t) { const float2 e = t * (2.0 / SIDE) - 1; float3 v = float3(e, 1 - abs(e.x) - abs(e.y)); const float k = saturate(-v.z); v.xy = abs(v.xy) - k; return rcp(dot(v, v) * sqrt(dot(v, v))); } // solid angle, up to a constant

float sees(Probe o, float3 d) { const float c = dot(o.n, d); return o.loose ? 0.35 + 0.65 * abs(c) : saturate(c + 0.12); } // how much a direction matters for the surface
float above(Probe o, float3 d) { return o.loose ? 1 : saturate(0.5 + 2.2 * dot(o.n, d)); } // the part of a direction that lies above the surface
// What a ray found: light (exposed), distance (0 = nothing, SKY = the sky), normal of what it hit, direction, whether the sun shines there
#define SKY 1000.0
struct Seen { float3 light, n, d; float far; bool sun; };
uint pack16(float2 v) { const int2 i = int2(round(clamp(v, -1, 1) * 32767)); return uint(i.x & 0xFFFF) | uint(i.y & 0xFFFF) << 16; }
float2 unpack16(uint v) { return max(float2(int(v << 16) >> 16, int(v) >> 16) / 32767.0, -1); }
uint4 packSeen(Seen s) { const float3 l = toHalf(s.light); return uint4(f32tof16(l.r) | f32tof16(l.g) << 16, f32tof16(l.b) | f32tof16(min(s.far, SKY)) << 16 | (s.sun ? 1u << 31 : 0), any(s.n != 0) ? pack16(octEncode(s.n)) | 1 : 0, pack16(octEncode(s.d))); }
Seen unpackSeen(uint4 v) { Seen s; s.light = float3(f16tof32(v.x & 0xFFFF), f16tof32(v.x >> 16), f16tof32(v.y & 0xFFFF)); s.far = f16tof32(v.y >> 16 & 0x7FFF); s.sun = v.y >> 31; s.n = v.z ? octDecode(unpack16(v.z)) : 0; s.d = octDecode(unpack16(v.w)); return s; }

[numthreads(8, 8, 1)] void place(uint2 tile : SV_DispatchThreadID) {
    if (tile.x >= g.tilesX || tile.y >= g.tilesY) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<uint4> o = ResourceDescriptorHeap[g.probes]; RWTexture2D<uint> oL = ResourceDescriptorHeap[g.link]; oL[tile] = NO_INDEX;
    static const uint2 other[5] = {uint2(0, 0), uint2(4, 4), uint2(4, 0), uint2(0, 4), uint2(2, 6)}; const uint2 j = jitterOf(g.jitter), last = uint2(g_frame.renderW, g_frame.renderH) - 1; uint2 at = 0, px = 0; float depth = 0;
    for (uint i = 0; i < 5 && depth <= 0; i++) { at = (j + other[i]) & 7; px = min(tile * TILE + at, last); depth = dT[px]; } if (depth <= 0) { o[tile] = 0; return; }
    Texture2D<float4> nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float3 p = worldFromDepth(px, depth), n = octDecode(nT[px].zw); float ior, leaf; const float4 m = mT[px]; unpackIor(m.w, m.y, ior, leaf); const bool loose = leaf > 0; o[tile] = packProbe(p, n, at, loose);
    if (!g_frame.historyValid) return; Texture2D<float2> motion = ResourceDescriptorHeap[g.motion]; Texture2D<uint4> pT = ResourceDescriptorHeap[g.prevProbes]; const float2 q = (float2(px) + motion[px] - float2(jitterOf(g.prevJitter))) / TILE; const int2 b = int2(floor(q)); const float s = spacing(p); float best = 1e9;
    for (uint k = 0; k < 4; k++) { const int2 t = b + int2(k & 1, k >> 1); if (any(t < 0) || t.x >= int(g.tilesX) || t.y >= int(g.tilesY)) continue; const Probe a = unpackProbe(pT[t]); if (!a.valid || (a.loose && !loose)) continue; /* leaves may go on with what the ground between them saw, not the other way round */ const float d = distance(a.p, p); if (d > (loose ? 1 + 0.3 * depth : s * 6) || (!loose && (abs(dot(a.p - p, n)) > s * 0.3 + 0.005 || dot(a.n, n) < 0.7))) continue; if (d < best) { best = d; oL[tile] = t.x | t.y << 16; } }
    if (best < 1e9) return; const int2 e = clamp(b, 1, int2(g.tilesX, g.tilesY) - 2); for (uint m = 0; m < 9; m++) { const int2 t = e + int2(m % 3, m / 3) - 1; const Probe a = unpackProbe(pT[t]); if (!a.valid || (!loose && dot(a.n, n) < 0.3)) continue; const float d = distance(a.p, p) * (1.5 - 0.5 * dot(a.n, n)); if (d < min(best, 0.5 + 0.6 * depth)) { best = d; oL[tile] = t.x | t.y << 16 | BORROWED; } }
}

// The brightest spot that a direction has shown lately: 4 + 4 bits where inside of its 16x16 parts, 8 bits how bright. Half of the rays of the direction go to the 4x4 parts around it:
// sunlight on a floor is often much smaller than a direction, and rays that find it only by chance are what makes light flicker
uint packPeak(uint2 at, float l) { return at.x | at.y << 4 | uint(clamp(round((log2(max(l, 1e-9)) + 10) * 10), 1, 255)) << 8; }
float peakLight(uint v) { return v >> 8 ? exp2(float(v >> 8) / 10 - 10) : 0; }
uint2 peakWindow(uint v) { return uint2(clamp(int2(v & 15, v >> 4 & 15) - 1, 0, 12)); }
float peakShare(uint v, uint2 at) { if (!(v >> 8)) return 1; const uint2 w = peakWindow(v); return all(at >= w) && all(at < w + 4) ? 8.5 : 0.5; } // how much more often than evenly this part is looked at

groupshared float gs_a[64], gs_b[64];
// Chooses the directions: many rays where the light came from in the last frames, a few everywhere else. guide: how many rays per unit of the unfolded sphere go there, and the window of the peak
[numthreads(64, 1, 1)] void aim(uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint2 tile = gid.xy, t = uint2(i & 7, i >> 3); Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; RWTexture2D<uint> oG = ResourceDescriptorHeap[g.outA]; const Probe o = unpackProbe(pT[tile]); const uint link = lT[tile]; const float2 c = float2(t) + 0.5; const float3 d = texelDir(c);
    const float see = sees(o, d) * above(o, d); float light = 1; uint peak = 0; if (link != NO_INDEX) { Texture2D<float4> f = ResourceDescriptorHeap[g.filtered]; Texture2D<uint> kT = ResourceDescriptorHeap[g.prevPeaks]; const uint2 q = linked(link) * SIDE + t; light = luminance(f[q].rgb); peak = kT[q]; } gs_a[i] = light; gs_b[i] = see * texelSize(c); GroupMemoryBarrierWithGroupSync();
    float sum = 0, w = 0, all = 0; uint k; for (k = 0; k < 64; k++) { sum += gs_a[k] * gs_b[k]; w += gs_b[k]; } const float base = 0.6 * sum / max(w, 1e-9) + 1e-7; for (k = 0; k < 64; k++) all += (gs_a[k] + base) * gs_b[k];
    const uint again = link != NO_INDEX && !(link & BORROWED) ? 1 : 0; const float N = float(g.rays - again); oG[tile * SIDE + t] = o.valid ? f32tof16(min((gs_a[i] + base) * gs_b[i] / max(all, 1e-12) * N * 16, 60000)) << 16 | (peak & 0xFFFF) : 0;
    if (i >= g.rays) return; RWStructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; const uint at = (tile.y * g.tilesX + tile.x) * g.rays + i; if (!o.valid) { aims[at] = NO_INDEX; return; } if (i < again) { aims[at] = REPEAT; return; }
    const float u = (i - again + frac(tile.x * 0.75487766625 + tile.y * 0.56984029100 + g_frame.frameIndex % 1024 * 0.61803398875)) / N * all; /* neighbours fill the gaps of each other: they share what they find */ float cum = 0; for (k = 0; k < 63; k++) { cum += (gs_a[k] + base) * gs_b[k]; if (cum >= u) break; } aims[at] = k;
}

[numthreads(64, 1, 1)] void trace(uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint ray = gid.y * 65535 * 64 + id.x; if (ray >= g.tilesX * g.tilesY * g.rays) return; StructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; RWStructuredBuffer<uint4> hits = ResourceDescriptorHeap[g.hits]; const uint k = aims[ray]; if (k == NO_INDEX) { hits[ray] = 0; return; }
    const uint at = ray / g.rays; uint2 tile = uint2(at % g.tilesX, at / g.tilesX); Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; const uint link = lT[tile]; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; uint4 packed = pT[tile]; Rng rng = makeRngWhite(tile, g_frame.frameIndex * 64 + ray % g.rays, 31); const bool again = k & REPEAT; Seen s; s.light = 0; s.n = 0; s.far = 0; s.d = 0; s.sun = false; float before = 0; uint dice = pcg(gid.x + pcg(gid.y + pcg(g_frame.frameIndex))) & 15; if (link != NO_INDEX) { Texture2D<float2> cT = ResourceDescriptorHeap[g.prevCalm]; if (cT[linked(link)].y > 0.03) { g_hurry = true; dice >>= 2; } }
    if (again) { // the same probe and the same direction as a ray of the last frame
        tile = linked(link); const uint which = 1 + (g_frame.frameIndex + tile.x * 3 + tile.y * 5) % (g.rays - 1); /* each ray of a probe has its own part of the world: neighbours check different ones, or a door could move while all of them look at the ceiling */ Texture2D<uint4> bT = ResourceDescriptorHeap[g.prevProbes]; packed = bT[tile]; rng = makeRngWhite(tile, (g_frame.frameIndex - 1) * 64 + which, 37); StructuredBuffer<uint4> hB = ResourceDescriptorHeap[g.prevHits]; s = unpackSeen(hB[(tile.y * g.tilesX + tile.x) * g.rays + which]); if (s.far <= 0) { hits[ray] = 0; return; } before = luminance(s.light) * g_frame.exposure / g_frame.prevExposure;
    } const Probe o = unpackProbe(packed);
    if (!again) { const uint2 t = uint2(k & 7, k >> 3); Texture2D<uint> gT = ResourceDescriptorHeap[g.guide]; const uint peak = gT[tile * SIDE + t] & 0xFFFF; const uint2 part = peak >> 8 && rng.white() < 0.5 ? peakWindow(peak) + min(uint2(float2(rng.white(), rng.white()) * 4), 3) : min(uint2(float2(rng.white(), rng.white()) * 16), 15); s.d = texelDir(float2(t) + (float2(part) + float2(rng.white(), rng.white())) / 16); s.d = octDecode(unpack16(pack16(octEncode(s.d)))); /* exactly what the repetition will read: through a narrow gap a tiny difference decides */ if (!o.loose && dot(s.d, o.n) <= 0) { hits[ray] = 0; return; } rng = makeRngWhite(tile, g_frame.frameIndex * 64 + ray % g.rays, 37); /* the repetition has to take the same numbers */ }
    const float3 d = s.d; const float side = dot(d, o.n); float hit; g_firstNormal = 0; g_firstSun = false;
    Path p; p.origin = offsetRay(o.p, side < 0 && o.loose ? -o.n : o.n); p.dir = d; p.T = 1; p.cone = 0; p.spread = 0.15; p.stage = STAGE_SHADE; p.inside = false; p.smooth = false; const float clear = o.loose ? min(max(0.5, spacing(o.p) * 3), 4) : 0, start = d.y > 0.25 ? clear : 0; p.origin += d * start; const float3 L = clampFirefly(tracePath(p, dice, rng, hit, clear - start), 8000); hit += start; // what single leaves next to a leaf hide changes with every leaf and every picture: only what is further away lights the plant, evenly
    if (again) { float now = luminance(L) * g_frame.exposure; if (abs(hit - s.far) < 0.02 + 0.02 * s.far && s.sun == g_firstSun) now = before = max(now, before); /* The light itself says nothing: the average of a cell always moves a little. Where the ray ends and whether the sun shines there is exactly the same as long as nothing moves */ hits[ray] = uint4(asuint(now), asuint(before), 1, 0); return; } s.light = L * g_frame.exposure; s.far = max(hit, 1e-3); s.n = g_firstNormal; s.sun = g_firstSun; hits[ray] = packSeen(s);
}

// How fast does the light change here? A ray of every probe repeats one of the last frame, with the same random numbers: as long as nothing changes it brings back the same light, without any noise. What differs over
// a neighbourhood and a few frames is a door that opens or a thing that rolls by. The memory of the probes and of the pixels is only as short as this rate asks for. Judging it from the light itself would take every rare
// bright ray for a change: a patch that lights up and fades away slowly.
// compare: sums over 5x5 probes and the last frames: light now, light before, the larger of both, square of the difference. Leaves in the wind change a ray here and there, brighter and darker: that evens out, only what goes one way in many rays counts. spread: the change per frame, 0 to 1, in a wide area or clearly close by
[numthreads(8, 8, 1)] void compare(uint2 tile : SV_DispatchThreadID) {
    if (tile.x >= g.tilesX || tile.y >= g.tilesY) return; StructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; StructuredBuffer<uint4> hits = ResourceDescriptorHeap[g.hits]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.outA]; float3 v[25]; uint n = 0; float mean = 0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) { const int2 q = int2(tile) + int2(x, y); if (any(q < 0) || q.x >= int(g.tilesX) || q.y >= int(g.tilesY)) continue; const uint r = (q.y * g.tilesX + q.x) * g.rays; if (aims[r] == NO_INDEX || !(aims[r] & REPEAT)) continue; const uint4 h = hits[r]; if (h.z != 1) continue; v[n] = float3(asfloat(h.xy), (3 - abs(x)) * (3 - abs(y)) / 9.0); mean += v[n].x + v[n].y; n++; }
    float4 s = 0; if (n > 0) { mean /= 2 * n; for (uint i = 0; i < n; i++) { const float2 e = min(v[i].xy, 5 * mean); s += float4(e, max(e.x, e.y), sq((e.x - e.y) / 32)) * v[i].z; } }
    Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; const uint link = lT[tile]; if (link != NO_INDEX) { Texture2D<float4> p = ResourceDescriptorHeap[g.prevPairs]; const float k = g_frame.exposure / g_frame.prevExposure; s += p[linked(link)] * float4(k.xxx, k * k) * 0.6; } o[tile] = float4(min(s, 60000));
}
#define HELD 0.96 // how much of a change is still felt one frame later
float changed(float4 s, float sure) { return max(abs(s.x - s.y) - sure * 32 * sqrt(max(s.w, 0)), 0) / max(s.z, 1e-4); }
[numthreads(8, 8, 1)] void spread(uint2 tile : SV_DispatchThreadID) {
    if (tile.x >= g.tilesX || tile.y >= g.tilesY) return; Texture2D<float4> iT = ResourceDescriptorHeap[g.radiance]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.calm]; const int2 last = int2(g.tilesX, g.tilesY) - 1; float4 wide = 0, near = 0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) { const float w = (3 - abs(x)) * (3 - abs(y)) / 9.0; wide += iT[clamp(int2(tile) + int2(x, y) * 3, 0, last)] * w; near += iT[clamp(int2(tile) + int2(x, y), 0, last)] * w; } const float all = changed(wide, 0.5), now = saturate(max(all, changed(near, 0.5) * 3)); float held = 0;
    if (g_frame.historyValid) { Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; Texture2D<float2> cT = ResourceDescriptorHeap[g.prevCalm]; const uint link = lT[tile]; const int2 q = link != NO_INDEX ? int2(linked(link)) : int2(tile); for (int k = 0; k < 5; k++) held = max(held, (k ? g_frame.frameIndex & 1 ? 0.9 : 0.98 : 1) * cT[clamp(q + (k ? int2(k == 1 ? 1 : k == 2 ? -1 : 0, k == 3 ? 1 : k == 4 ? -1 : 0) * (g_frame.frameIndex & 1 ? 5 : 1) /* a whole room learns of it within a few frames */ : 0), 0, last)].y * HELD); }
    held = max(held, saturate(changed(wide, 1.7) * 4 - 0.04)); if (g_frame.relit || g_frame.lightSpeed > 0) { Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const float3 p = unpackProbe(pT[tile]).p; if (g_frame.relit && inside(p, g_frame.lightStale)) held = 1; if (inside(p, g_frame.lightMoved)) held = max(held, g_frame.lightSpeed); } /* a lamp was switched: no ray ends anywhere else */ o[tile] = float2(max(now, held * 0.3), held); // light goes round a room many times: what a door has changed goes on changing for half a second
}
float memory(float change, float most, float least) { return clamp(0.4 / max(change, 1e-4), least, most); } // in frames

// The rays of this frame join what the probe saw before. A probe has only a few rays, but the ones around it look at nearly the same: what theirs have hit is seen from here as well, in a slightly
// other direction. So 9 probes share their hits. Each hit counts by one over the number of rays that all of them together send there on average (multiple importance sampling): a small bright spot that one ray
// meets by chance does not outshine everything when others were looking for it, and nothing counts twice. Also a direction without a ray counts, as dark
#define SHARED 9
#define MOST_HITS 144
static const int2 kAround[SHARED] = {int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1), int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1)};
groupshared float3 gs_p[SHARED], gs_n[SHARED]; groupshared uint gs_tile[SHARED]; /* 1 = usable, 2 = loose */ groupshared float4 gs_seen[MOST_HITS]; groupshared uint gs_where[MOST_HITS], gs_next[MOST_HITS], gs_head[64]; /* the hits of every direction as a list */ groupshared float2 gs_change[64];
[numthreads(64, 1, 1)] void blend(uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint2 tile = gid.xy, t = uint2(i & 7, i >> 3), px = tile * SIDE + t; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const Probe o = unpackProbe(pT[tile]); const float s = spacing(o.p); uint k; gs_head[i] = NO_INDEX;
    if (i < SHARED) { const int2 q = int2(tile) + kAround[i]; gs_tile[i] = 0; if (o.valid && all(q >= 0) && q.x < int(g.tilesX) && q.y < int(g.tilesY)) { const Probe b = unpackProbe(pT[q]); const float3 e = b.p - o.p; if (b.valid && b.loose) gs_tile[i] = 4; if (i == 0 || (b.valid && b.loose == o.loose && (o.loose ? length(e) < s * 4 : abs(dot(e, o.n)) < s * 0.2 + 0.002 && dot(b.n, o.n) > 0.9 && length(e) < s * 8))) { gs_p[i] = b.p; gs_n[i] = b.n; gs_tile[i] = b.loose ? 7 : 1; } } }
    GroupMemoryBarrierWithGroupSync(); bool grass = false; for (k = 0; k < SHARED; k++) grass = grass || (gs_tile[k] & 4); /* leaves, or ground that shows between them for a moment: a probe there is a new one all the time, and what it sees says little about a change */ const uint total = SHARED * g.rays; StructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; StructuredBuffer<uint4> hits = ResourceDescriptorHeap[g.hits]; Texture2D<uint> gT = ResourceDescriptorHeap[g.guide];
    for (k = i; k < total; k += 64) {
        gs_where[k] = NO_INDEX; const uint from = k / g.rays; if (!(gs_tile[from] & 1)) continue; const int2 q = int2(tile) + kAround[from]; const uint r = (q.y * g.tilesX + q.x) * g.rays + k % g.rays; if (aims[r] & REPEAT) continue; const Seen h = unpackSeen(hits[r]); if (h.far <= 0) continue; const bool sky = h.far >= SKY; const float3 X = gs_p[from] + h.d * h.far;
        const float3 to = X - o.p; const float far2 = max(dot(to, to), 1e-8); const float3 d = sky ? h.d : to * rsqrt(far2); if (!o.loose && dot(d, o.n) <= 0) continue; const bool flat = any(h.n != 0); const float ca = flat ? dot(h.n, -d) : 1; if (from && !sky && ca < 0.05) continue; float sum = 0;
        for (uint c = 0; c < SHARED; c++) { // how many rays per solid angle, as seen from here, does that probe send to this place?
            if (!(gs_tile[c] & 1)) continue; const float3 e = X - gs_p[c]; const float e2 = max(dot(e, e), 1e-8); const float3 dc = sky ? h.d : e * rsqrt(e2); if (!(gs_tile[c] & 2) && dot(dc, gs_n[c]) <= 0) continue; const float cc = flat ? dot(h.n, -dc) : 1; if (c && !sky && cc < 0.05) continue;
            const float2 v = saturate(octEncode(dc) * 0.5 + 0.5) * SIDE; const uint2 at = min(uint2(v), SIDE - 1); const uint gd = gT[(int2(tile) + kAround[c]) * SIDE + at]; const float size = abs(dc.x) + abs(dc.y) + abs(dc.z); sum += f16tof32(gd >> 16) * peakShare(gd & 0xFFFF, min(uint2((v - at) * 16), 15)) / (size * size * size) * (sky || c == 0 ? 1 : cc * far2 / (max(ca, 0.01) * e2));
        }
        if (sum <= 0) continue; const float2 v = saturate(octEncode(d) * 0.5 + 0.5) * SIDE; const uint2 at = min(uint2(v), SIDE - 1), part = min(uint2((v - at) * 16), 15); gs_seen[k] = float4(h.light, sky ? SKY : sqrt(far2)); gs_where[k] = at.x | at.y << 3 | part.x << 6 | part.y << 10 | f32tof16(min(1 / sum, 60000)) << 16; InterlockedExchange(gs_head[at.x | at.y << 3], k, gs_next[k]);
    }
    GroupMemoryBarrierWithGroupSync(); RWTexture2D<float4> oR = ResourceDescriptorHeap[g.outA]; RWTexture2D<uint> oC = ResourceDescriptorHeap[g.outB]; Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; if (!o.valid) { oR[px] = 0; oC[px] = 0; return; }
    const uint link = lT[tile]; const float2 c = float2(t) + 0.5; const float3 dir = texelDir(c); const float see = sees(o, dir), cover = above(o, dir); float4 now = 0, old = 0; float m = 0, n = 0; const uint was = gT[px] & 0xFFFF; float top = peakLight(was) * 0.93; uint2 topAt = uint2(was & 15, was >> 4 & 15);
    for (k = gs_head[i]; k < MOST_HITS; k = gs_next[k]) { const float4 h = gs_seen[k]; const float l = luminance(h.rgb); if (l > top) { top = l; topAt = uint2(gs_where[k] >> 6 & 15, gs_where[k] >> 10 & 15); } now.rgb += h.rgb * f16tof32(gs_where[k] >> 16); now.a += 1 / h.a; m++; } now.rgb *= 16 / (texelSize(c) * max(cover, 0.1));
    { RWTexture2D<uint> oK = ResourceDescriptorHeap[g.peaks]; oK[px] = top > 0 ? packPeak(topAt, top) : 0; }
    if (link != NO_INDEX) { Texture2D<float4> h = ResourceDescriptorHeap[g.prevRadiance]; Texture2D<uint> cT = ResourceDescriptorHeap[g.prevCounts]; const uint2 q = linked(link) * SIDE + t; old = h[q]; old.rgb *= g_frame.exposure / g_frame.prevExposure; n = float(cT[q]); if (link & BORROWED) n = min(n, grass ? 4 : 1); }
    const float share = see * texelSize(c); gs_change[i] = float2(n > 0 ? share : 0, luminance(old.rgb) * share); GroupMemoryBarrierWithGroupSync(); float2 sum = 0; for (k = 0; k < 64; k++) sum += gs_change[k]; GroupMemoryBarrierWithGroupSync(); if ((grass || (link != NO_INDEX && link & BORROWED)) && n <= 0 && sum.x > 0) { n = grass ? 3 : 1; old.rgb = sum.y / sum.x * 0.5; } // a leaf that goes on with what the ground saw knows nothing about the other half of the directions
    Texture2D<float2> calm = ResourceDescriptorHeap[g.calm]; const float change = calm[tile].x;
    float far = SKY; if (n <= 0 || (m <= 0 && old.a <= 0)) { float all = 0, fars = 0; far = 0; for (k = 0; k < total; k++) if (gs_where[k] != NO_INDEX) { all += luminance(gs_seen[k].rgb); far += 1 / gs_seen[k].a; fars++; } far = fars / max(far, 1e-3); if (n <= 0) { const float most = all / max(fars, 1) * 4, l = luminance(now.rgb); if (l > most) now.rgb *= most / l; } } // nothing to compare with but the other rays
    if (n > 0) { const float most = lerp(grass ? 0.3 : 1.5, 8, grass ? 0 : saturate(change * 10)) * sum.y / max(share, 1e-6) + 0.02, l = luminance(now.rgb); if (l > most) now.rgb *= most / l; } // no single ray may outshine everything else the probe knows: nine probes share it, and it would be a patch. Where light really comes from many rays go, and each counts little
    n = min(n, memory(change, KEEP - 1, grass ? 8 : 1));
    if (see * cover <= 0) { oR[px] = 0; oC[px] = 0; return; } oR[px] = float4(toHalf(lerp(old.rgb, now.rgb, 1 / (n + 1))), m > 0 ? min(m / now.a, SKY) : old.a > 0 ? old.a : far); /* nobody has looked there yet: as far as everything else */ oC[px] = uint(n + 1.5);
}

// A direction of a probe and the same direction of the probes around it: they see nearly the same as long as what they look at is far away compared to the distance between them
[numthreads(8, 8, 1)] void filter(uint2 px : SV_DispatchThreadID, uint2 tile : SV_GroupID, uint i : SV_GroupIndex) { // one group is one probe: it looks its neighbours up once for all directions
    Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; Texture2D<float4> rT = ResourceDescriptorHeap[g.radiance]; Texture2D<uint> cT = ResourceDescriptorHeap[g.counts]; Texture2D<float2> hT = ResourceDescriptorHeap[g.calm]; const bool hurry = hT[tile].y > 0.05; const int st = int(g.step) * (hurry ? 2 : 1); /* where a door opens few rays have found the new light so far: without this they are round patches */
    if (i < SHARED) { const int2 q = int2(tile) + kAround[i] * st; gs_tile[i] = 0; if (all(q >= 0) && q.x < int(g.tilesX) && q.y < int(g.tilesY)) { const Probe b = unpackProbe(pT[q]); gs_p[i] = b.p; gs_n[i] = b.n; gs_tile[i] = b.valid ? b.loose ? 3 : 1 : 0; } }
    GroupMemoryBarrierWithGroupSync(); RWTexture2D<float4> o = ResourceDescriptorHeap[g.outA]; if (!gs_tile[0]) { o[px] = 0; return; } const float3 ap = gs_p[0], an = gs_n[0]; const bool aLoose = gs_tile[0] & 2; const uint2 t = px % SIDE;
    const float4 c = rT[px]; const float3 d = texelDir(float2(t) + 0.5); const float n = float(cT[px]), own = 0.25 + n, s = spacing(ap) * st, reach = hurry ? 0.6 : 0.15; float4 sum = float4(c.rgb, 1) * own; float hit = c.a; if (n <= 0) hit = 1000;
    for (uint k = 1; k < SHARED; k++) {
        if (!gs_tile[k]) continue; const uint2 at = uint2(int2(tile) + kAround[k] * st) * SIDE + t; const float m = float(cT[at]); if (m <= 0) continue; const bool loose = gs_tile[k] & 2; const float3 bp = gs_p[k];
        const float plane = aLoose || (loose && n < 8) /* ground that shows between blades for a moment asks them */ ? distance(ap, bp) * 0.25 : abs(dot(bp - ap, an)), near = aLoose || loose ? 1 : sq(saturate(dot(an, gs_n[k]))) /* the other side of an edge sees only half of it */, w0 = m * exp2(-plane / (s * 0.25 + 1e-3)) * near; if (w0 < own * 0.002) continue;
        const float4 v = rT[at]; const float3 to = bp + d * min(v.a, max(hit, 0.05) * 1.5) - ap; const float turn = sqrt(max(2 - 2 * dot(to, d) * rsqrt(max(dot(to, to), 1e-12)), 0)); /* nearly the angle: where that probe saw something, looked at from here */ sum += float4(v.rgb, 1) * (w0 * saturate(1 - turn / reach));
    }
    o[px] = float4(toHalf(sum.rgb / sum.a), c.a);
}

groupshared float3 gs_light[64]; groupshared float4 gs_dir[64];
// Turns what a probe sees into the light on a surface, for 6x6 normals with a rim for smooth lookups: once for matt surfaces and once for the wide highlights of rough ones
[numthreads(64, 1, 1)] void integrate(uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint2 tile = gid.xy, t = uint2(i & 7, i >> 3), px = tile * SIDE + t; Texture2D<float4> rT = ResourceDescriptorHeap[g.radiance]; Texture2D<uint> cT = ResourceDescriptorHeap[g.counts]; const float2 c = float2(t) + 0.5; gs_light[i] = rT[px].rgb; gs_dir[i] = float4(texelDir(c), cT[px] > 0 ? texelSize(c) : texelSize(c) * 0.02); GroupMemoryBarrierWithGroupSync();
    float2 e = (c - 1) / 6 * 2 - 1; if (abs(e.x) > 1) e = float2(sign(e.x) * (2 - abs(e.x)), -e.y); if (abs(e.y) > 1) e = float2(-e.x, sign(e.y) * (2 - abs(e.y))); const float3 n = octDecode(e); float3 a = 0, b = 0; float wa = 0, wb = 0;
    for (uint k = 0; k < 64; k++) { const float x = saturate(dot(n, gs_dir[k].xyz)), wide = x * gs_dir[k].w, narrow = sq(sq(sq(x))) * gs_dir[k].w; a += gs_light[k] * wide; wa += wide; b += gs_light[k] * narrow; wb += narrow; }
    RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA], oB = ResourceDescriptorHeap[g.outB]; oA[px] = float4(toHalf(a / max(wa, 1e-6)), 1); oB[px] = float4(toHalf(b / max(wb, 1e-6)), 1);
}

// What hides the light closer than the distance between two probes: they are too far apart to notice it
float closeOpenness(Texture2D<float> dT, uint2 px, float depth, float3 p, float3 n, float3 v, float radius) {
    const float turn = frac(52.9829189 * frac(dot(float2(px) + 5.588238 * (g_frame.frameIndex & 63), float2(0.06711056, 0.00583715)))), jump = frac(turn * 7.13 + 0.37 * (g_frame.frameIndex & 15)); float open = 0;
    for (uint k = 0; k < 2; k++) {
        const float phi = (k + turn) * PI * 0.5; const float2 w = float2(cos(phi), sin(phi)); const float3 dir = g_frame.view[0].xyz * w.x - g_frame.view[1].xyz * w.y, ortho = dir - v * dot(dir, v), axis = normalize(cross(ortho, v)), pn = n - axis * dot(n, axis); const float len = max(length(pn), 1e-4), cn = saturate(dot(pn, v) / len), N = sign(dot(ortho, pn)) * acos(cn);
        float2 h = float2(cos(N - PI / 2), cos(N + PI / 2)); for (uint s = 0; s < 2; s++) for (uint j = 0; j < 3; j++) { const float2 at = float2(px) + 0.5 + w * (s ? 1.0 : -1.0) * (1 + (TILE * 1.5) * (j + jump) / 3); if (any(at < 0) || at.x >= g_frame.renderW || at.y >= g_frame.renderH) continue; const float z = dT[uint2(at)]; if (z <= 0) continue; const float3 d = worldFromDepth(uint2(at), z) - p; const float l = length(d), f = saturate(l / radius * 1.6 - 0.6); h[s] = max(h[s], lerp(dot(d, v) / max(l, 1e-5), s ? cos(N + PI / 2) : cos(N - PI / 2), f)); }
        const float h0 = N + max(-acos(clamp(h.x, -1, 1)) - N, -PI / 2), h1 = N + min(acos(clamp(h.y, -1, 1)) - N, PI / 2); open += len * 0.25 * ((-cos(2 * h0 - N) + cn + 2 * h0 * sin(N)) + (-cos(2 * h1 - N) + cn + 2 * h1 * sin(N)));
    } return saturate(open * 0.5);
}
float highlightOpen(float open, float nv, float rough) { return max(saturate(pow(nv + open, exp2(-16 * rough - 1)) - 1 + open), 0.02); }
float2 probeUv(int2 tile, float3 d) { return (float2(tile) * SIDE + 1 + (octEncode(d) * 0.5 + 0.5) * 6) / float2(g.tilesX * SIDE, g.tilesY * SIDE); }
// outA: light on the surface, w = number of frames; outB: light of the wide highlight
[numthreads(8, 8, 1)] void apply(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outA], oS = ResourceDescriptorHeap[g.outB]; const float depth = dT[px]; if (depth <= 0) { oD[px] = 0; oS[px] = 0; return; }
    Texture2D<float4> nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material], eT = ResourceDescriptorHeap[g.radiance], lT = ResourceDescriptorHeap[g.lobe]; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const float4 nn = nT[px], m = mT[px]; const float3 N = octDecode(nn.xy), G = octDecode(nn.zw), P = worldFromDepth(px, depth), V = normalize(g_frame.cameraPos.xyz - P), R = normalize(lerp(N, reflect(-V, N), (1 - m.x) * (sqrt(1 - m.x) + m.x))); /* where most of the light of a wide highlight comes from */ float ior, leaf; unpackIor(m.w, m.y, ior, leaf);
    const float2 at = (float2(px) - float2(jitterOf(g.jitter))) / TILE; const int2 b = int2(floor(at)); const float2 f = at - b; const float s = spacing(P); float3 d = 0, sp = 0; float2 turned = 0; float sum = 0, sure = 0, change = 0; bool grass = leaf > 0; const float matt = saturate((m.x - 0.5) * 3);
    for (uint k = 0; k < 4; k++) {
        const int2 o = int2(k & 1, k >> 1), t = clamp(b + o, 0, int2(g.tilesX, g.tilesY) - 1); const Probe q = unpackProbe(pT[t]); if (!q.valid) continue; const float3 to = q.p - P; grass = grass || q.loose;
        const float near = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y), same = leaf > 0 ? exp2(-length(to) / s * 0.35) : exp2(-abs(dot(to, G)) / (s * 0.12 + 1e-3)) * (q.loose ? 1 : sq(sq(saturate(dot(q.n, G)))) + 1e-3), /* a probe around the corner has seen the other half of the world */ w = (0.02 + near) * (same + 1e-4 * exp2(-length(to) / s) + 1e-6); sure += near * same;
        float3 e = eT.SampleLevel(s_clamp, probeUv(t, N), 0).rgb; if (leaf > 0) { e += eT.SampleLevel(s_clamp, probeUv(t, -G), 0).rgb * leaf * float3(1.25, 1.15, 0.4); turned += float2(luminance(e), luminance(eT.SampleLevel(s_clamp, probeUv(t, float3(0, 1, 0)), 0).rgb + eT.SampleLevel(s_clamp, probeUv(t, float3(0, -1, 0)), 0).rgb) * (0.5 + 0.55 * leaf)) * w; } d += e * w; sp += lerp(lT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, eT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, matt) * w; sum += w; { Texture2D<float2> cT = ResourceDescriptorHeap[g.calm]; change += cT[t].x * near; }
    }
    if (sure < 0.15 && leaf <= 0) { // none of them stands on this surface, for example where a door has just moved away: look further around, but not past something that is in front
        float3 d2 = 0, sp2 = 0; float w2 = 0; for (int y = -2; y <= 3; y++) for (int x = -2; x <= 3; x++) { const int2 t = b + int2(x, y); if (any(t < 0) || t.x >= int(g.tilesX) || t.y >= int(g.tilesY)) continue; const Probe q = unpackProbe(pT[t]); if (!q.valid || q.loose || dot(q.n, G) < 0.9) continue; const float off = abs(dot(q.p - P, G)); if (off > s * 0.3 + 0.004) continue;
            const float2 e = float2(t) - at; const float2 to = e * TILE; bool apart = false; for (float k = 0.25; k < 1; k += 0.25) { const int2 c = int2(float2(px) + to * k); const float z = dT[clamp(c, 0, int2(g_frame.renderW, g_frame.renderH) - 1)]; if (z <= 0 || abs(dot(worldFromDepth(c, z) - P, G)) > s * 0.5 + 0.01) { apart = true; break; } } if (apart) continue;
            const float v = exp2(-dot(e, e) * 0.7) + 1e-3; d2 += eT.SampleLevel(s_clamp, probeUv(t, N), 0).rgb * v; sp2 += lerp(lT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, eT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, matt) * v; w2 += v; }
        if (w2 > 0) { d = d2; sp = sp2; sum = w2; sure = 0.16; }
    }
    d /= max(sum, 1e-9); sp /= max(sum, 1e-9); float open = lerp(closeOpenness(dT, px, depth, P, N, V, leaf > 0 ? max(s * 1.5, 0.25) : s * 1.5), 1, leaf * 0.3), n = 1; // what is close hides light sharply, so it has a memory of its own that does not mix with other surfaces
    if (leaf > 0) { const float turn = clamp(turned.x / max(turned.y, 1e-9), 0.3, 2.2); d /= turn; open *= turn; } // which way a leaf points goes with it: the memory of plants is the light around them, whatever leaf is there now
    sure = clamp(sure * 2, 0.02, 1); // pictures in which no probe stands on this surface count little
    if (g_frame.historyValid) {
        Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; Texture2D<float> pD = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float4> pN = ResourceDescriptorHeap[g.prevNormal], hD = ResourceDescriptorHeap[g.histA], hS = ResourceDescriptorHeap[g.histB]; const int2 size = int2(g_frame.renderW, g_frame.renderH); const float2 q = float2(px) + mv[px]; const int2 c = int2(floor(q)); const float2 u = q - c; const float expected = -mul(g_frame.prevView, float4(P, 1)).z; float4 a = 0, e = 0, a2 = 0, e2 = 0; float w = 0, w2 = 0, w3 = 0, open3 = 0;
        for (uint i = 0; i < 4; i++) { const int2 o = int2(i & 1, i >> 1), t = c + o; if (any(t < 0) || any(t >= size)) continue; const float z = pD[t]; const float off = abs(z - expected); if (z <= 0 || off > 0.25 * expected + 0.1) continue; const float v = (o.x ? u.x : 1 - u.x) * (o.y ? u.y : 1 - u.y); const float4 hs = hS[t], hd = float4(hD[t].rgb / max(hs.w, 0.05), hD[t].w); const float4 hk = float4(hs.rgb / highlightOpen(hs.w, max(dot(N, V), 0), m.x), hs.w); a2 += hd * v; e2 += hk * v; w2 += v; const bool same = off <= 0.03 * expected + 0.02 && dot(octDecode(pN[t].xy), N) >= 0.8; if (same) { open3 += hs.w * v; w3 += v; } if (leaf <= 0 && !same) continue; a += hd * v; e += hk * v; w += v; }
        if (w <= 0.05 && w2 > 0.05) { a = a2; e = e2; w = w2; a.w = min(a.w, grass ? 10 * w2 : sure > 0.3 ? 0 : 0.1 * w2); /* where something has just moved away the light on it says nothing about what is behind: the sunny side of a door is thirty times as bright as the wall */ } if (w3 > 0.05) open = lerp(open3 / w3, open, 1 / min(a.w / w + 1, 16)); // between leaves every picture shows something else in the same place. What was next to it is closer to the truth than a single picture
        if (w > 0.05) { a /= w; e /= w; const float toNow = g_frame.exposure / g_frame.prevExposure; a.rgb *= toNow; e.rgb *= toNow; n = min(a.w + sure, memory(grass ? change * 0.5 : change, 32, 4)); const float k = min(sure / n, 1); d = lerp(a.rgb, d, k); sp = lerp(e.rgb, sp, k); } else n = sure;
    }
    oD[px] = float4(toHalf(d * open), n); oS[px] = float4(toHalf(sp * highlightOpen(open, max(dot(N, V), 0), m.x)), open);
}
