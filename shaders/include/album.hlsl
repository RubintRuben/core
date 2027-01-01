// What the probes have seen, kept by place (passes/gather.hlsl). A picture that turns quickly shows something else in every frame, and probes that start with a few rays of their own are a wall full of blotches. But most of
// what comes into view has been seen a moment ago: the settled probes leave what they know on a page, one for every cell of the radiance cache, and new ones begin with the pages around them. What the camera has not looked
// at yet a few rays per frame find out in advance (passes/tend.hlsl, around): when it turns there, the light is finished.
// albumOf: page of a cell plus one. album: whose page it is, where, when it was written, in which exposure, how often (8 bits) and the change of the lamps it knows about. albumLight: 64 directions, light and distance
#ifndef CORE_ALBUM_HLSL
#define CORE_ALBUM_HLSL
#include "include/cache.hlsl"
#define ALBUM_NEXT ALBUM // this page is none: owner counts the ones handed out
bool pageGood(AlbumPage a, uint cell) { return a.owner == cell + 1 && a.count >> 8 == g_frame.lightEpoch; }
uint pageOf(uint cell) { RWStructuredBuffer<uint> of = ResourceDescriptorHeap[g_frame.albumOf]; const uint s = of[cell]; if (!s) return NO_INDEX; RWStructuredBuffer<AlbumPage> album = ResourceDescriptorHeap[g_frame.album]; return pageGood(album[s - 1], cell) ? s - 1 : NO_INDEX; }
bool pageFits(AlbumPage a, float3 p, float3 n, float cell) { return abs(dot(float3(a.x, a.y, a.z) - p, n)) < 0.25 * cell && dot(octDecode(unpackSnorm16x2(a.normal)), n) > 0.8; } // a door and the wall around it are a few centimetres apart and a world of light
// Opens the page of a cell to write on it: false = somebody else has done so in this frame, or it belongs to another surface
bool pageOpen(uint cell, float3 p, float3 n, float size, out uint page, out AlbumPage was) {
    RWStructuredBuffer<uint> of = ResourceDescriptorHeap[g_frame.albumOf]; RWStructuredBuffer<AlbumPage> album = ResourceDescriptorHeap[g_frame.album]; const uint own = of[cell]; const bool mine = own && album[own - 1].owner == cell + 1; bool fresh = !mine || album[own - 1].count >> 8 != g_frame.lightEpoch; page = own - 1;
    if (!mine) { for (uint k = 0; k < 4; k++) { InterlockedAdd(album[ALBUM_NEXT].owner, 1, page); page %= ALBUM; if (g_frame.frameIndex - album[page].stamp > 8 || album[page].owner == 0) break; } /* the oldest one, but none that is in use */ }
    was = album[page]; if (!fresh && !pageFits(was, p, n, size)) { if (g_frame.frameIndex - was.stamp < 300) return false; fresh = true; }
    uint before; InterlockedExchange(album[page].stamp, g_frame.frameIndex, before); if (before == g_frame.frameIndex) return false; if (fresh) { was.count = 0; was.x = p.x; was.y = p.y; was.z = p.z; was.exposure = g_frame.exposure; }
    was.count &= 255; album[page].owner = cell + 1; of[cell] = page + 1; return true;
}
void pageClose(uint page, AlbumPage was, float3 p, float3 n, float share, uint count) { RWStructuredBuffer<AlbumPage> album = ResourceDescriptorHeap[g_frame.album]; const float3 at = lerp(float3(was.x, was.y, was.z), p, share); album[page].x = at.x; album[page].y = at.y; album[page].z = at.z; album[page].normal = packSnorm16x2(octEncode(n)); album[page].exposure = g_frame.exposure; album[page].count = min(count, 255) | g_frame.lightEpoch << 8; }
void pageWrite(uint page, uint i, float4 seen, float share, float scale, uint seed) { RWStructuredBuffer<uint2> light = ResourceDescriptorHeap[g_frame.albumLight]; const float4 old = unpackHalf4(light[page * 64 + i]) * float4(scale.xxx, 1), v = share >= 1 || old.a <= 0 ? seen : seen.a <= 0 ? old : lerp(old, seen, share); /* a = 0: nothing is known in this direction */ const uint a = pcg(seed), b = pcg(a); light[page * 64 + i] = packHalf4(v, float4(a & 0xFFFF, a >> 16, b & 0xFFFF, b >> 16) / 65536); }
bool lightMoves(float3 p) { return g_frame.lightSpeed > 0.02 && inside(p, g_frame.lightMoved); } // a lamp or a door is moving here: what was seen a moment ago says little
float4 pageRead(uint page, uint i) { RWStructuredBuffer<uint2> light = ResourceDescriptorHeap[g_frame.albumLight]; return unpackHalf4(light[page * 64 + i]); }
#endif
