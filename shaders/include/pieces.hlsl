// Light that is kept on the surfaces themselves, in pieces of some centimetres. Unlike places in the air a piece cannot see through its own wall, and it knows the shadow below a table.
// A piece is found by where it is and which of six ways it faces. Part of include/cache.hlsl, which asks here first
#ifndef CORE_PIECES_HLSL
#define CORE_PIECES_HLSL
struct Level { float3 origin; float cell; uint3 dims; uint first; };
struct StoredInfo { uint keys, pad0, place, light, seen, list, count, most; uint slots, beacons, live, liveAir; float fine, coarse; uint base, spots; uint airLight, airSeen, airState, pad; Level levels[2]; };
struct Place { float3 p; uint n; };
StoredInfo storedInfo() { StructuredBuffer<StoredInfo> b = ResourceDescriptorHeap[g_frame.stored]; return b[0]; }
Level level(uint i) { StructuredBuffer<StoredInfo> b = ResourceDescriptorHeap[g_frame.stored]; return b[0].levels[i]; }
bool indoors(float3 p) { const Level l = level(0); const float3 at = (p - l.origin) / l.cell; return all(at > 0) && all(at < float3(l.dims) - 1); }
// Two sizes: the large ones are everywhere and soon known, what a ray meets far away needs nothing better. Inside of houses small ones lie over them
bool isFine(Place o) { return o.n & 1; }
float sizeOfPiece(StoredInfo s, float3 p, bool fine) { return (fine ? s.fine : s.coarse) * (indoors(p) ? 1 : 3); }
uint packNormal(float3 n) { const uint2 v = uint2(round((octEncode(n) * 0.5 + 0.5) * 65535)); return v.x | v.y << 16; } // the lowest bit: a small piece, the next: the other one of its cell
float3 unpackNormal(uint v) { return octDecode(float2(v & 0xFFFF, v >> 16) / 65535 * 2 - 1); }
uint2 pieceKey(int3 c, uint face, bool fine, uint slots, float size) { const uint h = pcg(uint(c.x) + pcg(uint(c.y) + pcg(uint(c.z) + pcg(face + uint(size * 400) * 16)))); return uint2(h & (slots - 1), max(pcg(h ^ uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u), 1u)); }
#define PIECE_DEAD 500 // rounds of one that lies inside of something: nobody asks it, and the next that is found in the same cell takes its place
#define PIECE_DEAD_BITS 0x5FD0
#define PIECE_TRIES 12
#define PIECE_FLAT 0.25 // a piece is thinner than wide: a floor and the ceiling below it, a book and the table are not the same
int3 cellOf(float3 p, uint axis, float size) { float3 q = p / size; q[axis] /= PIECE_FLAT; return int3(floor(q)); }
// 0 = none, otherwise its number + 1
uint pieceFind(StoredInfo s, int3 c, uint face, bool fine, float size) {
    RWStructuredBuffer<uint2> k = ResourceDescriptorHeap[s.keys]; const uint2 key = pieceKey(c, face, fine, s.slots, size);
    for (uint i = 0; i < PIECE_TRIES; i++) { const uint2 v = k[(key.x + i) & (s.slots - 1)]; if (v.x == key.y) return v.y; if (v.x == 0) return 0; } return 0;
}
// light: what arrives from other surfaces and the sky, divided by pi; lamps: directly from lamps; sun: how much of the piece lies in the sun; way: where the light comes from (brightness), for bumpy surfaces; n: rounds
struct Piece { float3 light; float n; float3 way; float sun; float3 lamps, albedo, glow; uint room; };
struct PieceBits { uint4 a, b; };
uint asHalf(float v) { return f32tof16(clamp(v, -65000, 65000)); }
PieceBits packPiece(Piece q) { PieceBits v; v.a = uint4(asHalf(q.light.x) | asHalf(q.light.y) << 16, asHalf(q.light.z) | asHalf(q.n) << 16, asHalf(q.way.x) | asHalf(q.way.y) << 16, asHalf(q.way.z) | uint(saturate(q.sun) * 1023 + 0.5) << 16 | (q.room & 63) << 26); const uint3 c = uint3(sqrt(saturate(q.albedo)) * 1023 + 0.5); v.b = uint4(asHalf(q.lamps.x) | asHalf(q.lamps.y) << 16, asHalf(q.lamps.z) | (q.room >> 6 & 0xFFFF) << 16, c.x | c.y << 10 | c.z << 20 | (q.room >> 22 & 3) << 30, packGlow(q.glow)); return v; }
uint roomOf(PieceBits v) { return v.a.w >> 26 | (v.b.y >> 16) << 6 | (v.b.z >> 30) << 22; }
Piece unpackPiece(PieceBits v) { Piece q; q.light = f16tof32(uint3(v.a.x, v.a.x >> 16, v.a.y)); q.n = f16tof32(v.a.y >> 16); q.way = f16tof32(uint3(v.a.z, v.a.z >> 16, v.a.w)); q.sun = (v.a.w >> 16 & 1023) / 1023.0; q.lamps = f16tof32(uint3(v.b.x, v.b.x >> 16, v.b.y)); const float3 c = float3(v.b.z & 1023, v.b.z >> 10 & 1023, v.b.z >> 20 & 1023) / 1023; q.albedo = c * c; q.glow = unpackGlow(v.b.w); q.room = roomOf(v); return q; }
// room: how far one can go from the middle of the piece along the surface before something stands in the way, in four directions of 6 bits. A wall goes on above the ceiling, and up there is another light
#define ROOM_FAR 1.5
uint mainAxis(float3 n) { const float3 a = abs(n); return a.x > a.y && a.x > a.z ? 0 : a.y > a.z ? 1 : 2; }
float inRoom(uint room, float3 d, uint axis, float size) { const float2 at = float2(d[(axis + 1) % 3], d[(axis + 2) % 3]) / size; const uint4 r = uint4(room, room >> 6, room >> 12, room >> 18) & 63; const float4 left = select(r == 63, 9, r * (ROOM_FAR / 62)) - float4(at.x, -at.x, at.y, -at.y); return saturate(min(min(left.x, left.y), min(left.z, left.w)) * 10 + 1); }
// A thin wall can stand in the middle of a cell. Its two sides have nothing to do with each other, so such a cell has two pieces: the second belongs to whatever the first cannot reach
#define OTHER_SIDE 8
bool reaches(StoredInfo s, uint id, float3 p, uint axis, float size) { RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[s.light]; const PieceBits v = li[id]; const float n = f16tof32(v.a.y >> 16); if (n < 1 || n >= PIECE_DEAD) return true; RWStructuredBuffer<Place> pl = ResourceDescriptorHeap[s.place]; return inRoom(roomOf(v), p - pl[id].p, axis, size) >= 0.5; }
uint pieceFor(StoredInfo s, float3 p, uint face, bool fine, float size) { const int3 c = cellOf(p, face >> 1, size); const uint id = pieceFind(s, c, face, fine, size); if (!id || reaches(s, id - 1, p, face >> 1, size)) return id; const uint other = pieceFind(s, c, face | OTHER_SIDE, fine, size); return other && reaches(s, other - 1, p, face >> 1, size) ? other : 0; } // none: a third place in one cell, the ledge below a door
void pieceAdd(StoredInfo s, float3 p, float3 n, bool fine) {
    const uint face = cacheFace(n); const float size = sizeOfPiece(s, p, fine); const int3 c = cellOf(p, face >> 1, size); RWStructuredBuffer<uint2> k = ResourceDescriptorHeap[s.keys]; RWStructuredBuffer<Place> pl = ResourceDescriptorHeap[s.place]; Place q; q.p = p; q.n = (packNormal(n) & ~3u) | (fine ? 1 : 0);
    for (uint side = 0; side < 2; side++, q.n |= 2) { const uint2 key = pieceKey(c, side ? face | OTHER_SIDE : face, fine, s.slots, size); bool next = false;
        for (uint i = 0; i < PIECE_TRIES && !next; i++) { const uint at = (key.x + i) & (s.slots - 1); uint v = k[at].x; if (v == key.y) { const uint old = k[at].y; if (!old) return; RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[s.light]; if (li[old - 1].a.y >> 16 == PIECE_DEAD_BITS) { pl[old - 1] = q; li[old - 1].a.y = 0; return; } if (reaches(s, old - 1, p, face >> 1, size)) return; next = true; continue; } if (v) continue; InterlockedCompareExchange(k[at].x, 0, key.y, v); if (v == key.y) return; if (v) continue;
            RWStructuredBuffer<uint> count = ResourceDescriptorHeap[s.count]; uint id; InterlockedAdd(count[0], 1, id); if (id >= s.most) return; pl[id] = q; k[at].y = id + 1; return; }
        if (!next) return; }
}
// Where two walls touch, a place may lie a hair behind the edge, and its piece would be one inside of the wall: the way it was seen from leads out into the open
float3 openSide(float3 p, float3 n, float3 toEye, float far) { return p + (toEye - n * dot(toEye, n)) * far; }
#define LIGHT_SCALE 1000.0 // half floats: a dark cellar and the sun on a wall both have to fit
float3 pieceShine(Piece q, float3 n) { return (q.albedo * ((q.light + q.lamps) / LIGHT_SCALE + q.sun * sunOn(n)) + q.glow); }
// What `base` says about a large piece where something has changed (y >> 16): 1 to 5 its first steps, AGAIN until half of its rounds, AGAIN_HALF from there on until it is finished. Young: it was not well known before either
#define AGAIN 6
#define AGAIN_HALF 15
#define AGAIN_YOUNG 16
// White walls hand what was there to each other for a very long time: a room that has got dark would stay grey. Where much has gone, everything that has lost some (WAS_LESS) starts from nothing, out of sight: until it knows enough the picture goes on
// showing the light of before (HELD, base = that light) and then fades into the new one
#define HELD 14
#define WAS_LESS 23
float3 shownLight(StoredInfo s, uint i, Piece q) { if (q.n >= 48) return q.light; RWStructuredBuffer<uint2> b = ResourceDescriptorHeap[s.base]; const uint2 v = b[i]; return v.y >> 16 == HELD ? lerp(f16tof32(uint3(v.x, v.x >> 16, v.y)), q.light, smoothstep(8, 32, q.n)) : q.light; }
bool settled(StoredInfo s, uint i) { RWStructuredBuffer<uint2> b = ResourceDescriptorHeap[s.base]; const uint v = b[i].y >> 16; return v != 0 && !(v & AGAIN_YOUNG); } // it was well known before something there has changed
// A small piece whose light has changed and that has not been worked out again yet: until then the large one knows better
bool waits(StoredInfo s, uint i) { RWStructuredBuffer<uint2> b = ResourceDescriptorHeap[s.base]; const uint m = b[i].y >> 16; return m == 1 || m == 2; }
static float g_fresh; // how much of the light that was read last is being learned for the first time
float freshOf(StoredInfo s, uint i, float n) { RWStructuredBuffer<uint2> b = ResourceDescriptorHeap[s.base]; const uint2 v = b[i]; const uint m = v.y >> 16; if (m == 0 && v.x) return 1 - smoothstep(60, 150, float(g_frame.frameIndex - v.x)); /* x: the picture in which it had its last important round. The clock counts, not the rounds: those may all come within a moment */ return n < 44 && (m == 0 || ((m & 7) > 5 && (m & AGAIN_YOUNG))) ? 1 - smoothstep(24, 44, n) : 0; }
// Light on a surface: rgb, w = how much is known about it. lean: where it comes from, its product with N says how much more or less a bump that faces N gets than the flat surface. 0: from everywhere
float towardOf(float3 lean, float3 N) { return any(lean != 0) ? clamp(dot(N, lean), 0.15, 2.5) : 1; }
#define LITTLE 0.025 // a piece that counts for less is not asked at all: taken off everywhere, so that none comes or goes with a step
float4 storedLean(StoredInfo s, float3 P, float3 G, bool fine, out float3 lean, bool mark, uint what) { // what: 0 = light of other surfaces, 1 = and of lamps, 2 = what lamps that move send back
    const float size = sizeOfPiece(s, P, fine); const float3 g2 = max(G * G - 0.12, 0); const float all1 = 1 / dot(g2, 1); float4 sum = 0; float3 way = 0; float there = 0; lean = 0; g_fresh = 0;
    RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[s.light]; RWStructuredBuffer<Place> pl = ResourceDescriptorHeap[s.place]; RWStructuredBuffer<uint> seen = ResourceDescriptorHeap[s.seen];
    // Which cells at all? Found out first, because threads run side by side: each of them would wait through the steps that only others need
    uint todo = 0, a; for (a = 0; a < 3; a++) { const float wa = g2[a] * all1; if (wa < 0.02) continue; const uint a1 = (a + 1) % 3, a2 = (a + 2) % 3; const float2 at = float2(P[a1], P[a2]) / size - 0.5, f = at - floor(at);
        for (uint k = 0; k < 4; k++) { const float2 e = float2(k & 1, k >> 1), t = lerp(1 - f, f, e), to = (e - f) * size; const float w = t.x * t.y * wa; if (w <= LITTLE) continue; const float up = clamp((P[a] - (to.x * G[a1] + to.y * G[a2]) / G[a]) / (size * PIECE_FLAT), -1e6, 1e6) - 0.5, v = up - floor(up); if (w * (1 - v) > LITTLE) todo |= 1u << (a * 8 + k); if (w * v > LITTLE) todo |= 16u << (a * 8 + k); } }
    while (todo) { const uint j = firstbitlow(todo), k = j & 7; todo &= todo - 1; a = j >> 3; const uint face = a * 2 + (G[a] > 0 ? 0 : 1), a1 = (a + 1) % 3, a2 = (a + 2) % 3; const float2 at = float2(P[a1], P[a2]) / size - 0.5, b = floor(at), f = at - b, e = float2(k & 1, k >> 1 & 1), t = lerp(1 - f, f, e), to = (e - f) * size;
        const float up = clamp((P[a] - (to.x * G[a1] + to.y * G[a2]) / G[a]) / (size * PIECE_FLAT), -1e6, 1e6), h = floor(up - 0.5), v = up - 0.5 - h; float w = t.x * t.y * (k >> 2 ? v : 1 - v) * g2[a] * all1 - LITTLE; // where the surface passes the middle of that column
        int3 c; c[a] = int(h) + int(k >> 2); c[a1] = int(b.x + e.x); c[a2] = int(b.y + e.y); uint id = pieceFind(s, c, face, fine, size); if (!id) continue; Piece q = unpackPiece(li[id - 1]); Place o = pl[id - 1]; float in1 = inRoom(q.room, P - o.p, a, size); if (q.n >= 1 && q.n < PIECE_DEAD && in1 < 0.5) { const uint other = pieceFind(s, c, face | OTHER_SIDE, fine, size); if (other) { id = other; q = unpackPiece(li[id - 1]); o = pl[id - 1]; in1 = inRoom(q.room, P - o.p, a, size); } } if (mark) seen[id - 1] = g_frame.frameIndex << 1 | 1; if (q.n < 1 || q.n >= PIECE_DEAD) continue;
            const float away = dot(P - o.p, G) / (size * PIECE_FLAT); w *= exp(-away * away) * in1; if (w < 1e-5) continue; there += w; w *= fine ? smoothstep(12, 24, q.n) /* until then its light is still grainy, and the large ones show */ : q.n < 9 && !settled(s, id - 1) ? smoothstep(0.5, 9, q.n) : 1; if (what == 2) { RWStructuredBuffer<uint2> v = ResourceDescriptorHeap[s.live]; const uint2 l = v[id - 1]; if (((g_frame.frameIndex - (l.y >> 16)) & 0xFFFF) > 12) continue; sum += float4(f16tof32(uint3(l.x, l.x >> 16, l.y)), 1) * w; } else { const float3 l = fine ? q.light : shownLight(s, id - 1, q); sum += float4(what ? l + q.lamps : l, 1) * w; } way += q.way * w; g_fresh += freshOf(s, id - 1, q.n) * w; }
    if (sum.w <= 1e-4) return 0; g_fresh /= sum.w; const float flat = dot(G, way); if (flat > 1e-6) lean = way / flat; return float4(sum.rgb / sum.w, saturate(sum.w / there) * smoothstep(0.02, 0.1, there));
}
float4 storedLayer(StoredInfo s, float3 P, float3 G, float3 N, bool fine, out float toward, bool mark, uint what) { float3 lean; const float4 c = storedLean(s, P, G, fine, lean, mark, what); toward = towardOf(lean, N); return c; }
float4 storedBoth(StoredInfo s, float3 P, float3 G, out float3 lean, out float detail, bool mark, bool lamps) { // detail: how much of it comes from small pieces
    float4 c = storedLean(s, P, G, true, lean, mark, lamps ? 1 : 0); detail = c.w; if (c.w > 0.999) return c; const float small = g_fresh; float3 l2; const float4 far = storedLean(s, P, G, false, l2, mark, lamps ? 1 : 0); if (far.w <= 0) { g_fresh = small; return c; }
    const float a = c.w, b = (1 - c.w) * far.w; lean = ((any(lean != 0) ? lean : G) * a + (any(l2 != 0) ? l2 : G) * b) / (a + b); g_fresh = max((small * a + g_fresh * b) / (a + b), small * smoothstep(0, 0.03, a)) /* as soon as small ones begin to take over from the large one */; return float4((c.rgb * a + far.rgb * b) / (a + b), a + b);
}
float4 storedLight(StoredInfo s, float3 P, float3 G, float3 N, out float toward, out float detail, bool mark, bool lamps = false) { float3 lean; const float4 c = storedBoth(s, P, G, lean, detail, mark, lamps); toward = towardOf(lean, N); return c; }
// ---- places in the air ----
#define AIR_ROW 256
#define AIR_DEAD 0x80000000u // inside of a wall
uint2 airTile(uint probe) { return uint2(probe % AIR_ROW, probe / AIR_ROW) * 8; }
float2 airUv(uint probe, float3 d) { return (float2(airTile(probe)) + 1 + (octEncode(d) * 0.5 + 0.5) * 6) / float2(AIR_ROW * 8, 4096); }
// The eight places around a point in the air. Which of them it can see only a ray knows for certain (fog.hlsl): one is picked by its weight, and one behind a wall is taken out. sum < 0: beyond all places, there is only the sky
struct AirPlaces { float w[8]; uint id[8]; float3 at[8]; float sum; };
AirPlaces airPlaces(float3 P, float dice) {
    const StoredInfo s = storedInfo(); Texture2D<float2> fT = ResourceDescriptorHeap[s.airSeen]; StructuredBuffer<uint> st = ResourceDescriptorHeap[s.airState]; AirPlaces o = (AirPlaces)0; o.sum = -1; uint k;
    for (uint i = 0; i < 2 && o.sum <= 0; i++) { const Level l = s.levels[i]; const float3 at = (P - l.origin) / l.cell, rim = min(at, float3(l.dims) - 1 - at); if (saturate(min(rim.x, min(rim.y, rim.z))) <= dice) continue; const int3 b = int3(floor(at)); const float3 f = at - b; o.sum = 0;
        for (k = 0; k < 8; k++) { o.w[k] = 0; const int3 e = int3(k & 1, k >> 1 & 1, k >> 2), c = b + e; if (any(c < 0) || any(c >= int3(l.dims))) continue; const uint probe = l.first + c.x + (c.y + c.z * l.dims.y) * l.dims.x, v = st[probe]; if ((v & AIR_DEAD) || !(v & 0xFFFF)) continue; o.id[k] = probe; o.at[k] = l.origin + float3(c) * l.cell; const float3 from = P - o.at[k], a = lerp(1 - f, f, float3(e)); const float far = length(from); float w = 1;
            const float2 m = fT.SampleLevel(s_clamp, airUv(probe, from / max(far, 1e-5)), 0); if (far > m.x) { const float q = max(abs(m.y - m.x * m.x), sq(0.03 * l.cell)), x = q / (q + sq(far - m.x)); w = max(x * x * x, 0.002); } o.w[k] = w * (a.x * a.y * a.z + 1e-4); o.sum += o.w[k]; } } return o;
}
// How bright it is there, the mean of all directions: what a surface facing n gets and one facing away from it, together
float3 airOf(uint probe, float3 n) { Texture2D<float4> lT = ResourceDescriptorHeap[storedInfo().airLight]; return (lT.SampleLevel(s_clamp, airUv(probe, n), 0).rgb + lT.SampleLevel(s_clamp, airUv(probe, -n), 0).rgb) * (0.5 / LIGHT_SCALE); }
#define PIECE_CELL 0x80000000u // number of a piece where otherwise the number of a cell stands
// The piece at a place or, by chance, one next to it, so that rays do not see borders. 0 = none
uint pieceNear(StoredInfo s, float3 p, float3 n, float3 dice, out Piece q) {
    const uint axis = mainAxis(n); RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[s.light]; RWStructuredBuffer<Place> pl = ResourceDescriptorHeap[s.place]; q = (Piece)0;
    for (uint m = 0; m < 2; m++) { const float size = sizeOfPiece(s, p, m == 0); const float3 d = (dice - 0.5) * size, slide = d - n * dot(d, n); for (uint k = 0; k < 2; k++) { const uint id = pieceFind(s, cellOf(k ? p : p + slide, axis, size), cacheFace(n), m == 0, size); if (!id) continue; q = unpackPiece(li[id - 1]); if (q.n >= (m ? 1 : 6) && q.n < PIECE_DEAD && (k || inRoom(q.room, p - pl[id - 1].p, axis, size) > 0.4)) return id; } } return 0;
}
#endif
