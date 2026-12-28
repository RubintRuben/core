// Light that other surfaces and the sky send, gathered by probes on the screen. One path per pixel is far too few for smooth walls: what a filter
// makes of its noise are blotches. A probe for every 8x8 pixels looks into all directions instead, sends its rays where the light came from before, remembers
// what it saw, and compares it with its neighbours direction by direction. A pixel then reads the probes around it with its own normal. Order of the passes:
// place -> aim -> trace -> blend -> filter (twice) -> integrate -> apply
#include "include/path.hlsl"
#include "include/fast.hlsl"
struct Push { uint depth, normal, material, motion, probes, prevProbes, link, radiance; uint prevRadiance, counts, prevCounts, filtered, aims, hits, outA, outB; uint histA, histB, prevDepth, prevNormal, tilesX, tilesY, rays, jitter; uint prevJitter, step, lobe, peaks, prevPeaks, picture; };
ConstantBuffer<Push> g : register(b0);
#define TILE 8        // pixels between two probes
#define SIDE 8        // a probe sees 8x8 directions
#define MOST_RAYS 32
#define KEEP (o.loose ? 24.0 : 3.0) // frames that a probe remembers. Leaves move and hide each other: long memory instead of sharp shadows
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
// Chooses the directions: many rays where the light came from in the last frames, a few everywhere else
[numthreads(64, 1, 1)] void aim(uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint2 tile = gid.xy, t = uint2(i & 7, i >> 3); Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; const Probe o = unpackProbe(pT[tile]); const uint link = lT[tile]; const float2 c = float2(t) + 0.5; const float3 d = texelDir(c);
    const float see = sees(o, d); float light = 1; if (link != NO_INDEX) { Texture2D<float4> f = ResourceDescriptorHeap[g.filtered]; light = luminance(f[linked(link) * SIDE + t].rgb); } gs_a[i] = light; gs_b[i] = see * texelSize(c); GroupMemoryBarrierWithGroupSync();
    if (i >= g.rays) return; RWStructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; const uint at = (tile.y * g.tilesX + tile.x) * g.rays + i; if (!o.valid) { aims[at] = NO_INDEX; return; }
    float sum = 0, w = 0, all = 0; uint k; for (k = 0; k < 64; k++) { sum += gs_a[k] * gs_b[k]; w += gs_b[k]; } const float base = 0.6 * sum / max(w, 1e-9) + 1e-7; for (k = 0; k < 64; k++) all += (gs_a[k] + base) * gs_b[k];
    const float u = (i + frac(tile.x * 0.75487766625 + tile.y * 0.56984029100 + g_frame.frameIndex % 1024 * 0.61803398875)) / g.rays * all; /* neighbours fill the gaps of each other: the filter joins them */ float cum = 0; for (k = 0; k < 63; k++) { cum += (gs_a[k] + base) * gs_b[k]; if (cum >= u) break; } aims[at] = k | f32tof16(min(all / (max((gs_a[k] + base) * gs_b[k], 1e-12) * g.rays), 60000)) << 16; // the direction and one over its share of the rays
}

float2 screenUv(float4 q) { return float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); }
// The same without rays: follows the direction through the picture. Hits have the light of the last picture. Where the picture ends, the open sky of that place shines in, and what hides the sky there is lit like this place is from the other side
float3 lookAround(Probe o, float3 d, uint link, inout Rng rng, out float hit) {
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; const float2 size = float2(g_frame.renderW, g_frame.renderH); const float s = spacing(o.p), jump = rng.white(); const float3 from = o.p + (dot(d, o.n) < 0 ? -o.n : o.n) * (0.01 + s * 0.15); float free = 0; hit = 1000; const uint N = 14;
    for (uint i = 0; i < N; i++) {
        const float t = 24 * pow((i + 0.2 + 0.8 * jump) / N, 2.5) + s * 0.3, step = t - free; const float4 q = mul(g_frame.worldToClipNoJitter, float4(from + d * t, 1)); if (q.w <= g_frame.cameraPos.w) break; const float2 uv = screenUv(q); if (any(uv <= 0) || any(uv >= 1)) break; const float z = dT[uint2(uv * size)]; if (z <= 0 || q.w < z + 0.01 + q.w * 0.002) { free = t; continue; }
        if (q.w > z + 0.1 + step * 1.3 + q.w * 0.01) break; /* behind something: nobody knows */ if (g.picture == NO_INDEX) { const float up = openness(o.p, o.n, float3(0, 1, 0), jump); hit = t; return g_frame.groundColor.rgb * 0.5 * up * up; }
        const float4 a = mul(g_frame.prevWorldToClipNoJitter, float4(g_frame.cameraPos.xyz + primaryRay(uv) * z, 1)); const float2 b = screenUv(a); if (a.w <= 0 || any(b <= 0) || any(b >= 1)) break; Texture2D<float4> pT = ResourceDescriptorHeap[g.picture]; hit = t; return min(pT[uint2(b * size)].rgb / g_frame.prevExposure, 200 / g_frame.prevExposure);
    }
    const float3 end = from + d * free, back = free > 0.6 ? -d : dot(d, o.n) < 0 ? -o.n : o.n; /* where there is certainly free space */ float3 seen; const bool glow = glowOnTheWay(o.p, dot(d, o.n) < 0 ? -o.n : o.n, d, free, jump, seen, hit); float pass = 1; if (glow && underRoof(o.p) && !underRoof(o.p + d * hit)) pass = openness(end, back, normalize(float3(d.x, max(d.y, 0), d.z)), jump); /* something bright outside: only as far as one can look out in that direction */ if (glow && pass >= 1) return seen; float3 below; if (!glow && d.y < -0.03 && groundOnTheWay(from, d, free, jump, below, hit)) return below; const float far = hit; hit = 1000; const float open = openness(end, back, d, jump); const float up = openness(end, back, float3(0, 1, 0), jump); float3 solid = g_frame.groundColor.rgb * 0.5 * up * up; // outside it is about as bright as the ground
    if (link != NO_INDEX) { Texture2D<float4> eT = ResourceDescriptorHeap[g.lobe]; const float2 at = (float2(linked(link)) * SIDE + 1 + (octEncode(-d) * 0.5 + 0.5) * 6) / float2(g.tilesX * SIDE, g.tilesY * SIDE); solid = lerp(eT.SampleLevel(s_clamp, at, 0).rgb / g_frame.prevExposure * 0.45, solid, 0.6 * up); }
    if (glow) { hit = far; return lerp(solid, seen, pass); } return lerp(solid, skyRadiance(d, 3), open);
}
#ifdef PICTURE
float3 lastPicture(float3 p) { if (g.picture == NO_INDEX) return -1; const float4 a = mul(g_frame.prevWorldToClipNoJitter, float4(p, 1)); const float2 b = screenUv(a); if (a.w <= 0 || any(b <= 0) || any(b >= 1)) return -1; Texture2D<float4> pT = ResourceDescriptorHeap[g.picture]; return min(pT[uint2(b * float2(g_frame.renderW, g_frame.renderH))].rgb, 200) / g_frame.prevExposure; }
[numthreads(8, 8, 1)] void remember(uint2 tile : SV_DispatchThreadID) { // what the camera sees now lights other places when it looks away. Probes in the same cell overwrite each other, over the frames all have a say
    if (tile.x >= g.tilesX || tile.y >= g.tilesY) return; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const Probe o = unpackProbe(pT[tile]); if (!o.valid) return; const float3 L = lastPicture(o.p); const int3 c = int3(floor((o.p - o.n * 0.02) / OPEN_CELL)); if (L.x < 0 || any(c < g_frame.openCells.xyz) || any(c >= g_frame.openCells.xyz + OPEN_CELLS)) return;
    RWTexture3D<float4> oG = ResourceDescriptorHeap[g_frame.glowOut]; const uint3 at = uint3(c & (OPEN_CELLS - 1)); const float4 v = oG[at]; const float n = v.a * 10; oG[at] = float4(toHalf((v.rgb * n + L) / (n + 1)), min(n + 1, 10) / 10);
}
[numthreads(4, 4, 4)] void forget(uint3 id : SV_DispatchThreadID) { // cells in which there is nothing any more: the picture shows something behind them
    RWTexture3D<float4> oG = ResourceDescriptorHeap[g_frame.glowOut]; const float4 v = oG[id]; if (v.a <= 0) return; const int3 c = g_frame.openCells.xyz + ((int3(id) - g_frame.openCells.xyz) & (OPEN_CELLS - 1)); const float4 q = mul(g_frame.worldToClipNoJitter, float4((float3(c) + 0.5) * OPEN_CELL, 1)); if (q.w < 1) return; const float2 uv = screenUv(q), r = OPEN_CELL * 0.6 / (q.w * g_frame.pixelSpread * g_frame.renderH) * float2(g_frame.renderH / g_frame.renderW, 1); if (any(uv - r < 0) || any(uv + r > 1)) return;
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; const float2 size = float2(g_frame.renderW, g_frame.renderH); for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { const float z = dT[uint2((uv + r * float2(x, y)) * size)]; if (z > 0 && z < q.w + OPEN_CELL) return; } oG[id] = v.a > 0.05 ? float4(v.rgb, v.a * 0.8) : 0;
}
[numthreads(64, 1, 1)] void look(
#else
[numthreads(64, 1, 1)] void trace(
#endif
    uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint ray = gid.y * 65535 * 64 + id.x; if (ray >= g.tilesX * g.tilesY * g.rays) return; StructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; RWStructuredBuffer<float4> hits = ResourceDescriptorHeap[g.hits]; uint k = aims[ray]; if (k == NO_INDEX) return; k &= 63;
    const uint at = ray / g.rays; const uint2 tile = uint2(at % g.tilesX, at / g.tilesX); Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const Probe o = unpackProbe(pT[tile]); Rng rng = makeRngWhite(tile, g_frame.frameIndex * 64 + ray % g.rays, 31); const uint2 t = uint2(k & 7, k >> 3); Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; const uint link = lT[tile]; uint peak = 0; if (link != NO_INDEX) { Texture2D<uint> kT = ResourceDescriptorHeap[g.prevPeaks]; peak = kT[linked(link) * SIDE + t]; }
    const uint2 part = peak >> 8 && rng.white() < 0.5 ? peakWindow(peak) + min(uint2(float2(rng.white(), rng.white()) * 4), 3) : min(uint2(float2(rng.white(), rng.white()) * 16), 15); const float3 at0 = texelDir(float2(t) + (float2(part) + float2(rng.white(), rng.white())) / 16), d = o.loose || dot(at0, o.n) > 0 ? at0 : reflect(at0, o.n); /* a direction half below the surface shows what is above it, not the inside of the thing itself */ const float side = dot(d, o.n); float hit;
#ifdef PICTURE
    const float3 L = lookAround(o, d, link, rng, hit);
#else
    Path p; p.origin = offsetRay(o.p, side < 0 && o.loose ? -o.n : o.n); p.dir = d; p.T = 1; p.cone = 0; p.spread = 0.15; p.stage = STAGE_SHADE; p.inside = false; p.smooth = false; const float clear = o.loose ? min(max(0.5, spacing(o.p) * 3), 4) : 0, start = d.y > 0.25 ? clear : 0; p.origin += d * start; const float3 L = clampFirefly(tracePath(p, pcg(gid.x + pcg(gid.y + pcg(g_frame.frameIndex))) & 15, rng, hit, clear - start), 8000); hit += start; // what single leaves next to a leaf hide changes with every leaf and every picture: only what is further away lights the plant, evenly
#endif
    hits[ray] = float4(toHalf(L * g_frame.exposure / peakShare(peak, part)), asfloat((asuint(min(hit, 1000)) & ~0xFFu) | part.x | part.y << 4));
}

groupshared float4 gs_hit[MOST_RAYS]; groupshared uint gs_at[MOST_RAYS]; groupshared float2 gs_change[64];
// The rays of this frame join what the probe saw before. Each counts by one over its probability, also a direction without a ray counts (as dark): a plain average
// over the rays of a direction would get too dark, because what looks dark by chance is not looked at again for a long time
[numthreads(64, 1, 1)] void blend(uint3 gid : SV_GroupID, uint i : SV_GroupIndex) {
    const uint2 tile = gid.xy, t = uint2(i & 7, i >> 3), px = tile * SIDE + t; if (i < g.rays) { StructuredBuffer<uint> aims = ResourceDescriptorHeap[g.aims]; StructuredBuffer<float4> hits = ResourceDescriptorHeap[g.hits]; const uint at = (tile.y * g.tilesX + tile.x) * g.rays + i; gs_at[i] = aims[at]; gs_hit[i] = hits[at]; }
    GroupMemoryBarrierWithGroupSync(); RWTexture2D<float4> oR = ResourceDescriptorHeap[g.outA]; RWTexture2D<uint> oC = ResourceDescriptorHeap[g.outB]; Texture2D<uint> lT = ResourceDescriptorHeap[g.link]; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; const Probe o = unpackProbe(pT[tile]); if (!o.valid) { oR[px] = 0; oC[px] = 0; return; }
    const uint link = lT[tile]; const float2 c = float2(t) + 0.5; const float see = sees(o, texelDir(c)); float4 now = 0, old = 0; float m = 0, n = 0; uint k, peak = 0; if (link != NO_INDEX) { Texture2D<uint> kT = ResourceDescriptorHeap[g.prevPeaks]; peak = kT[linked(link) * SIDE + t]; } const uint was = peak; float top = peakLight(peak) * 0.93; uint2 topAt = uint2(peak & 15, peak >> 4 & 15);
    for (k = 0; k < g.rays; k++) if ((gs_at[k] & 63) == i) { const uint2 part = uint2(asuint(gs_hit[k].a) & 15, asuint(gs_hit[k].a) >> 4 & 15); const float l = luminance(gs_hit[k].rgb) * peakShare(was, part); if (l > top) { top = l; topAt = part; } now.rgb += gs_hit[k].rgb * f16tof32(gs_at[k] >> 16); now.a += 1 / max(gs_hit[k].a, 1e-3); m++; }
    { RWTexture2D<uint> oK = ResourceDescriptorHeap[g.peaks]; oK[px] = top > 0 ? packPeak(topAt, top) : 0; }
    if (link != NO_INDEX) { Texture2D<float4> h = ResourceDescriptorHeap[g.prevRadiance]; Texture2D<uint> cT = ResourceDescriptorHeap[g.prevCounts]; const uint2 q = linked(link) * SIDE + t; old = h[q]; old.rgb *= g_frame.exposure / g_frame.prevExposure; n = float(cT[q]); if (link & BORROWED) n = min(n, 1); }
    const float share = see * texelSize(c); gs_change[i] = float2(n > 0 ? share : 0, luminance(old.rgb) * share); GroupMemoryBarrierWithGroupSync(); float far = 0; for (k = 0; k < g.rays; k++) far += 1 / max(gs_hit[k].a, 1e-3); far = g.rays / max(far, 1e-3); float2 sum = 0; for (k = 0; k < 64; k++) sum += gs_change[k]; GroupMemoryBarrierWithGroupSync(); if ((o.loose || (link != NO_INDEX && link & BORROWED)) && n <= 0 && sum.x > 0) { n = o.loose ? 3 : 1; old.rgb = sum.y / sum.x * 0.5; } // a leaf that goes on with what the ground saw knows nothing about the other half of the directions
    if (n > 0) { const float most = (o.loose ? 6 : g_frame.flags & FRAME_FLAG_FAST ? 10 : 30) * sum.y / max(share, 1e-6) + 0.02, l = luminance(now.rgb); if (l > most) now.rgb *= most / l; } // no single ray may outshine everything else the probe knows
    gs_change[i] = n > 0 ? float2(luminance(now.rgb), luminance(old.rgb)) * share : 0; GroupMemoryBarrierWithGroupSync(); sum = 0; for (k = 0; k < 64; k++) sum += gs_change[k];
    n = min(n, lerp(KEEP - 1, o.loose ? 12 : 1, smoothstep(0.35, 0.75, abs(sum.x - sum.y) / max(sum.x + sum.y, 1e-4)))); // a lamp went on or off
    if (see <= 0) { oR[px] = 0; oC[px] = 0; return; } oR[px] = float4(toHalf(lerp(old.rgb, now.rgb, 1 / (n + 1))), m > 0 ? min(m / now.a, 1000) : old.a > 0 ? old.a : far); /* nobody has looked there yet: as far as everything else */ oC[px] = uint(n + 1.5);
}

// A direction of a probe and the same direction of the probes around it: they see nearly the same as long as what they look at is far away compared to the distance between them
[numthreads(8, 8, 1)] void filter(uint2 px : SV_DispatchThreadID) {
    const uint2 tile = px / SIDE, t = px % SIDE; if (tile.x >= g.tilesX || tile.y >= g.tilesY) return; Texture2D<uint4> pT = ResourceDescriptorHeap[g.probes]; Texture2D<float4> rT = ResourceDescriptorHeap[g.radiance]; Texture2D<uint> cT = ResourceDescriptorHeap[g.counts]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.outA]; const Probe a = unpackProbe(pT[tile]); if (!a.valid) { o[px] = 0; return; }
    const float4 c = rT[px]; const float3 d = texelDir(float2(t) + 0.5); const float n = float(cT[px]), own = 0.25 + n, s = spacing(a.p) * g.step; float4 sum = float4(c.rgb, 1) * own; float hit = c.a; if (n <= 0) hit = 1000;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        if (!x && !y) continue; const int2 q = int2(tile) + int2(x, y) * int(g.step); if (any(q < 0) || q.x >= int(g.tilesX) || q.y >= int(g.tilesY)) continue; const Probe b = unpackProbe(pT[q]); if (!b.valid) continue; const uint2 at = q * SIDE + t; const float m = float(cT[at]); if (m <= 0) continue;
        const float plane = a.loose ? distance(a.p, b.p) * 0.25 : abs(dot(b.p - a.p, a.n)); const float4 v = rT[at]; const float3 to = b.p + d * min(v.a, max(hit, 0.05) * 1.5) - a.p; const float turn = acos(clamp(dot(normalize(to), d), -1, 1)); // where that probe saw something, looked at from here
        const float w = m * exp2(-plane / (s * 0.25 + 1e-3)) * saturate(1 - turn / 0.15) * (a.loose || b.loose ? 1 : sq(saturate(dot(a.n, b.n)))); /* the other side of an edge sees only half of it */ sum += float4(v.rgb, 1) * w;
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
    const float2 at = (float2(px) - float2(jitterOf(g.jitter))) / TILE; const int2 b = int2(floor(at)); const float2 f = at - b; const float s = spacing(P); float3 d = 0, sp = 0; float2 turned = 0; float sum = 0, sure = 0, lo = 1e9, hi = 0; const float matt = saturate((m.x - 0.5) * 3);
    for (uint k = 0; k < 4; k++) {
        const int2 o = int2(k & 1, k >> 1), t = clamp(b + o, 0, int2(g.tilesX, g.tilesY) - 1); const Probe q = unpackProbe(pT[t]); if (!q.valid) continue; const float3 to = q.p - P;
        const float near = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y), same = leaf > 0 ? exp2(-length(to) / s * 0.35) : exp2(-abs(dot(to, G)) / (s * 0.12 + 1e-3)) * (q.loose ? 1 : sq(sq(saturate(dot(q.n, G)))) + 1e-3), /* a probe around the corner has seen the other half of the world */ w = (0.02 + near) * (same + 1e-4 * exp2(-length(to) / s) + 1e-6); sure += near * same;
        float3 e = eT.SampleLevel(s_clamp, probeUv(t, N), 0).rgb; if (leaf > 0) { e += eT.SampleLevel(s_clamp, probeUv(t, -G), 0).rgb * leaf * float3(1.25, 1.15, 0.4); turned += float2(luminance(e), luminance(eT.SampleLevel(s_clamp, probeUv(t, float3(0, 1, 0)), 0).rgb + eT.SampleLevel(s_clamp, probeUv(t, float3(0, -1, 0)), 0).rgb) * (0.5 + 0.55 * leaf)) * w; } if (same > 0.3 && leaf <= 0) { const float l = luminance(e); lo = min(lo, l); hi = max(hi, l); } d += e * w; sp += lerp(lT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, eT.SampleLevel(s_clamp, probeUv(t, R), 0).rgb, matt) * w; sum += w;
    }
    d /= max(sum, 1e-9); sp /= max(sum, 1e-9); float open = lerp(closeOpenness(dT, px, depth, P, N, V, leaf > 0 ? max(s * 1.5, 0.25) : s * 1.5), 1, leaf * 0.3), n = 1; // what is close hides light sharply, so it has a memory of its own that does not mix with other surfaces
    if (leaf > 0) { const float turn = clamp(turned.x / max(turned.y, 1e-9), 0.3, 2.2); d /= turn; open *= turn; } // which way a leaf points goes with it: the memory of plants is the light around them, whatever leaf is there now
    sure = clamp(sure * 2, 0.02, 1); // pictures in which no probe stands on this surface count little
    if (g_frame.historyValid) {
        Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; Texture2D<float> pD = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float4> pN = ResourceDescriptorHeap[g.prevNormal], hD = ResourceDescriptorHeap[g.histA], hS = ResourceDescriptorHeap[g.histB]; const int2 size = int2(g_frame.renderW, g_frame.renderH); const float2 q = float2(px) + mv[px]; const int2 c = int2(floor(q)); const float2 u = q - c; const float expected = -mul(g_frame.prevView, float4(P, 1)).z; float4 a = 0, e = 0, a2 = 0, e2 = 0; float w = 0, w2 = 0, w3 = 0, open3 = 0;
        for (uint i = 0; i < 4; i++) { const int2 o = int2(i & 1, i >> 1), t = c + o; if (any(t < 0) || any(t >= size)) continue; const float z = pD[t]; const float off = abs(z - expected); if (z <= 0 || off > 0.25 * expected + 0.1) continue; const float v = (o.x ? u.x : 1 - u.x) * (o.y ? u.y : 1 - u.y); const float4 hs = hS[t], hd = float4(hD[t].rgb / max(hs.w, 0.05), hD[t].w); const float4 hk = float4(hs.rgb / highlightOpen(hs.w, max(dot(N, V), 0), m.x), hs.w); a2 += hd * v; e2 += hk * v; w2 += v; const bool same = off <= 0.03 * expected + 0.02 && dot(octDecode(pN[t].xy), N) >= 0.8; if (same) { open3 += hs.w * v; w3 += v; } if (leaf <= 0 && !same) continue; a += hd * v; e += hk * v; w += v; }
        if (w <= 0.05 && w2 > 0.05) { a = a2; e = e2; w = w2; a.w = min(a.w, 10 * w2); } if (w3 > 0.05) open = lerp(open3 / w3, open, 1 / min(a.w / w + 1, 16)); // between leaves every picture shows something else in the same place. What was next to it is closer to the truth than a single picture
        if (w > 0.05) { a /= w; e /= w; const float toNow = g_frame.exposure / g_frame.prevExposure; a.rgb *= toNow; e.rgb *= toNow; const float most = g_frame.flags & FRAME_FLAG_FAST ? 20 : 32; /* without rays light goes round through the pictures: every round takes that long */ n = min(a.w + sure, most); const float was = luminance(a.rgb); if (hi > 0) n = min(n, lerp(most, 3, sure * smoothstep(1.5, 4, max(was / max(hi, 1e-5), lo / max(was, 1e-5))))); /* outside of everything that the probes around see: the light has changed */ const float k = min(sure / n, 1); d = lerp(a.rgb, d, k); sp = lerp(e.rgb, sp, k); } else n = sure;
    }
    oD[px] = float4(toHalf(d * open), n); oS[px] = float4(toHalf(sp * highlightOpen(open, max(dot(N, V), 0), m.x)), open);
}
