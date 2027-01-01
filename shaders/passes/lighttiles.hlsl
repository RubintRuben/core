// Picks the lights that matter for every 16x16 pixel tile. Drawing lights by power alone almost never finds the small lamp next to a wall among
// hundreds of others; that shows up as sparkling noise. A tile looks at up to 64 lights from a random point of its own and keeps 8 of them;
// of a glowing mesh it also chooses the triangle, so that few samples go to the side that faces away.
#include "include/light.hlsl"
struct Push { uint depth, output; };
ConstantBuffer<Push> g : register(b0);
groupshared float2 s_weight[64]; groupshared float s_invPdf[64]; groupshared uint s_light[64]; // weights by brightness, and by its square root

// For lighting = Fast: always the same 8 strongest lamps of a tile, so there is no noise. Weighs every lamp by what it can do at the nearest point of the tile.
[numthreads(1, 1, 1)] void nearest(uint3 tile : SV_GroupID) {
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; RWStructuredBuffer<uint4> o = ResourceDescriptorHeap[g.output]; const uint2 last = uint2(g_frame.renderW, g_frame.renderH) - 1; float3 lo = 1e9, hi = -1e9; uint i, k;
    for (k = 0; k < 16; k++) { const uint2 px = min(tile.xy * 16 + uint2(k & 3, k >> 2) * 5, last); const float d = depthT[px]; if (d > 0) { const float3 p = worldFromDepth(px, d); lo = min(lo, p); hi = max(hi, p); } }
    float best[LIGHT_TILE_SLOTS]; uint id[LIGHT_TILE_SLOTS]; for (k = 0; k < LIGHT_TILE_SLOTS; k++) { best[k] = 0; id[k] = NO_INDEX; }
    if (hi.x >= lo.x) for (i = 0; i < g_frame.lightCount; i++) {
        Light L = loadLight(i); if (!asLamp(L)) continue; float3 c; float r; lightBounds(L, c, r); const float a = max(length(c - clamp(c, lo - 0.3, hi + 0.3)) - r, 0); if (a > L.range) continue; float w = max3(float3(L.cr, L.cg, L.cb)) / sq(a + r + 0.3); uint n = i;
        if (w > best[LIGHT_TILE_SLOTS - 1]) for (k = 0; k < LIGHT_TILE_SLOTS; k++) if (w > best[k]) { const float t = best[k]; best[k] = w; w = t; const uint m = id[k]; id[k] = n; n = m; }
    }
    for (k = 0; k < LIGHT_TILE_SLOTS; k++) o[(tile.y * lightTilesX() + tile.x) * LIGHT_TILE_SLOTS + k] = uint4(id[k], 0, asuint(1.0), 0);
}
// The same with rays: up to 32 lamps of a tile, those that can do most at one of 16 places in it, four in every slot. Judging by a box around the whole tile instead would take the lamps in the air between a thing and the
// wall behind it, and leave out the one right beside it: the edges of the tiles showed
[numthreads(8, 8, 1)] void many(uint2 tile : SV_DispatchThreadID) { // one thread per tile
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; RWStructuredBuffer<uint4> o = ResourceDescriptorHeap[g.output]; const uint2 last = uint2(g_frame.renderW, g_frame.renderH) - 1; if (tile.x >= lightTilesX() || tile.y * 16 > last.y) return; float3 at[16], lo = 1e9, hi = -1e9; uint places = 0, i, k, found = 0, weakest = 0; float best[LAMPS_LISTED]; uint id[LAMPS_LISTED]; for (k = 0; k < LAMPS_LISTED; k++) { best[k] = 0; id[k] = NO_INDEX; }
    for (k = 0; k < 16; k++) { const uint2 px = min(tile * 16 + uint2(k & 3, k >> 2) * 5, last); const float d = depthT[px]; if (d > 0) { const float3 p = worldFromDepth(px, d); at[places++] = p; lo = min(lo, p); hi = max(hi, p); } } for (k = places; k < 16; k++) at[k] = 0;
    if (places) for (i = 0; i < g_frame.lightCount; i++) {
        Light L = loadLight(i); if (!L.shape && !asLamp(L)) continue; float3 c; float r; lightBounds(L, c, r); if (distance(c, clamp(c, lo, hi)) > r + L.range * 1.1 + 0.1) continue; float a = 1e9; for (k = 0; k < places; k++) a = min(a, distance(c, at[k])); a = max(a - r, 0); if (a > L.range * 1.1 + 0.1) continue; const float w = max3(float3(L.cr, L.cg, L.cb)) / sq(a + r + 0.1);
        if (found < LAMPS_LISTED) { best[found] = w; id[found] = i; found++; continue; } if (found == LAMPS_LISTED) { found++; for (k = 1; k < LAMPS_LISTED; k++) if (best[k] < best[weakest]) weakest = k; }
        if (w > best[weakest]) { best[weakest] = w; id[weakest] = i; weakest = 0; for (k = 1; k < LAMPS_LISTED; k++) if (best[k] < best[weakest]) weakest = k; }
    }
    for (k = 0; k < LAMPS_LISTED / 4; k++) o[(tile.y * lightTilesX() + tile.x) * LIGHT_TILE_SLOTS + k] = uint4(id[k * 4], id[k * 4 + 1], id[k * 4 + 2], id[k * 4 + 3]);
}
[numthreads(64, 1, 1)] void main(uint3 tile : SV_GroupID, uint i : SV_GroupIndex) {
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; RWStructuredBuffer<uint4> o = ResourceDescriptorHeap[g.output]; const uint n = g_frame.lightCount, count = min(n, 64);
    uint seed = pcg(tile.x + pcg(tile.y + pcg(g_frame.frameIndex))); float d = 0; uint2 px = 0;
    for (uint k = 0; k < 8 && d <= 0; k++) { seed = pcg(seed); px = min(tile.xy * 16 + uint2(seed & 15, (seed >> 4) & 15), uint2(g_frame.renderW, g_frame.renderH) - 1); d = depthT[px]; }
    Rng rng = makeRng(px, g_frame.frameIndex, 40 + i); rng.state = pcg(rng.state + i * 7919); s_weight[i] = 0; s_invPdf[i] = 0; s_light[i] = 0;
    if (i < count) {
        LightPick p; if (n <= 64) { p.light = i; p.invPdf = 1; p.L = loadLight(i); } else { p = pickLight(rng); p.invPdf /= 64; }
        // Never zero: whatever shines on any pixel of the tile must have a chance, or its light would be missing
        float t = max(luminance(float3(p.L.cr, p.L.cg, p.L.cb)), 1e-9); if (d > 0) { float3 c; float r; lightBounds(p.L, c, r); const float3 q = worldFromDepth(px, d) - c; const float a = max(length(q) - r, 0) + r * 0.5 + 0.05; t /= a * a; if (p.L.type == LIGHT_SPOT && dot(normalize(q), float3(p.L.dx, p.L.dy, p.L.dz)) < p.L.cosOuter) t *= 0.05; if (p.L.type != LIGHT_MESH && a > p.L.range + r) t *= 0.01; }
        s_weight[i] = float2(t, sqrt(t)) * p.invPdf; s_invPdf[i] = p.invPdf; s_light[i] = p.light;
    }
    GroupMemoryBarrierWithGroupSync(); if (i >= LIGHT_TILE_SLOTS) return;
    // Half of the slots go by the square root: where the brightest light is in shadow the others have to be found as well. Every slot knows how likely both halves were to choose its light.
    float2 sum = 0; for (uint a = 0; a < count; a++) sum += s_weight[a]; const bool half2 = i & 1; float x = rng.next() * (half2 ? sum.y : sum.x); uint b = 0; for (; b < count - 1; b++) { x -= half2 ? s_weight[b].y : s_weight[b].x; if (x < 0) break; }
    const float2 chance = s_weight[b] / sum; float W = s_invPdf[b] / max(0.5 * (chance.x + chance.y), 1e-20); uint prim = 0; const Light L = loadLight(s_light[b]);
    if (L.type == LIGHT_MESH && !L.shape) {
        const Instance inst = loadInstance(L.extra); const Geometry geo = loadGeometry(loadMesh(inst.mesh).geometryOffset + asuint(L.dx)); const uint tris = max(geo.triangleCount, 1), T = min(tris, 12); const bool both = loadMaterial(materialIndex(inst, geo)).flags & MAT_DOUBLE_SIDED;
        const float3 P = d > 0 ? worldFromDepth(px, d) : 0; const bool mirrored = dot(cross(inst.world[0].xyz, inst.world[1].xyz), inst.world[2].xyz) < 0; float total = 0, chosen = 1;
        for (uint j = 0; j < T; j++) {
            const uint q = tris <= T ? j : min(uint(rng.white() * tris), tris - 1); const uint3 idx = loadIndices(geo, q); const float3 p0 = mulPoint(inst.world, loadPosition(geo, idx.x)), e1 = mulPoint(inst.world, loadPosition(geo, idx.y)) - p0, e2 = mulPoint(inst.world, loadPosition(geo, idx.z)) - p0;
            const float3 cr = cross(e1, e2) * (mirrored ? -1 : 1), v = P - (p0 + (e1 + e2) / 3); const float a2 = dot(v, v), c = dot(cr, v) / sqrt(a2 + 1e-9); float t = d > 0 ? ((both ? abs(c) : max(c, 0)) + 0.05 * length(cr)) / (a2 + length(cr) + 1e-4) : length(cr); t = max(t, 1e-9); total += t; if (rng.white() * total < t) { prim = q; chosen = t; }
        }
        W *= total / chosen * tris / T;
    }
    o[(tile.y * lightTilesX() + tile.x) * LIGHT_TILE_SLOTS + i] = uint4(s_light[b], prim, asuint(W), 0);
}
