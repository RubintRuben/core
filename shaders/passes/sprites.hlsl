// 2D scenes: sprites with bindless textures in one draw call, lights with soft shadows from a distance field, and global light by radiance cascades (Alexander Sannikov).
#include "include/material.hlsl"
struct Sprite2D { float2 pos, ax, ay, uv0, uv1; uint2 color; uint tex, normal; uint flags; float emissive; uint material; float pad; }; // flags: 1 lit, 2 casts shadows, 4 smooth, 8 additive, 16 repeats, 32 round soft dot without texture
struct Light2D { float2 pos; float radius, height; float3 color; float size; float2 dir; float cosIn, cosOut; uint shadow; float depth; float2 pad; };
struct View2D { float2 center, extent; float2 regionMin, regionTexel; /* world per texel, y down */ float2 size, regionSize; float2 lowSize; float2 pad0; float3 ambient; float gi; float3 background; uint lightCount; uint lights, lit, glow, normal, scene, sdf, giTex, output; float bounce, time; uint emission, sceneColor; float4 prevRegion; uint prevGi, pad1, pad2, pad3; }; // 176 bytes, the same as in sprites.cpp
struct Push { uint view, sprites, a, b, c, d, e, f; float4 p; };
ConstantBuffer<Push> g : register(b0);
View2D view() { StructuredBuffer<View2D> b = ResourceDescriptorHeap[g.view]; return b[0]; }

struct V { float4 pos : SV_Position; float2 uv : UV; float2 world : WORLD; nointerpolation uint id : ID; };
V vsMain(uint v : SV_VertexID) {
    StructuredBuffer<Sprite2D> b = ResourceDescriptorHeap[g.sprites]; const View2D w = view(); uint id = v / 6, k = v % 6; const float2 c = float2(k == 1 || k == 2 || k == 4, k == 2 || k == 4 || k == 5); const Sprite2D s = b[id]; V o; o.world = s.pos + s.ax * (c.x * 2 - 1) + s.ay * (1 - c.y * 2); o.uv = lerp(s.uv0, s.uv1, c); o.id = id;
    const float2 q = g.a ? (o.world - w.regionMin) / (w.regionTexel * w.regionSize) : float2(0.5, 0.5) + (o.world - w.center) / (w.extent * 2) * float2(1, -1); o.pos = float4(q * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
float4 sampleSprite(Sprite2D s, float2 uv, uint tex, bool smooth_) {
    if (tex == NO_INDEX) { if (s.flags & 32) { const float r = length(uv * 2 - 1); return float4(1, 1, 1, smoothstep(1, 0, r)); } return 1; } Texture2D<float4> t = ResourceDescriptorHeap[tex]; float2 dx = ddx(uv), dy = ddy(uv); if (s.flags & 16) uv = frac(uv); float2 size; t.GetDimensions(size.x, size.y); if (smooth_) { if (!(s.flags & 16)) { const float2 lo = min(s.uv0, s.uv1) + 0.5 / size, hi = max(s.uv0, s.uv1) - 0.5 / size; uv = clamp(uv, lo, max(lo, hi)); } return t.SampleGrad(s_aniso, uv, dx, dy); }
    const float2 p = uv * size, w = max(abs(dx) * size + abs(dy) * size, 1e-5); if (max(w.x, w.y) > 1.5) return t.SampleGrad(s_clamp, uv, dx, dy); // smaller than its pixels: the usual filter
    const float2 seam = floor(p + 0.5); float2 q = seam + clamp((p - seam) / w, -0.5, 0.5); if (!(s.flags & 16)) { const float2 lo = min(s.uv0, s.uv1) * size + 0.5, hi = max(s.uv0, s.uv1) * size - 0.5; q = clamp(q, lo, max(lo, hi)); } return t.SampleLevel(s_clamp, q / size, 0); // sharp pixels with smooth edges
}
struct Out { float4 lit : SV_Target0; float4 glow : SV_Target1; float4 normal : SV_Target2; };
void shade(V i, out Sprite2D s, out float4 c, out float3 glow) {
    StructuredBuffer<Sprite2D> b = ResourceDescriptorHeap[g.sprites]; s = b[i.id]; const float4 tint = float4(f16tof32(s.color.x), f16tof32(s.color.x >> 16), f16tof32(s.color.y), f16tof32(s.color.y >> 16)); c = sampleSprite(s, i.uv, s.tex, (s.flags & 4) != 0) * tint; glow = c.rgb * s.emissive;
#if CORE_CUSTOM
    if (s.material != NO_INDEX) { StructuredBuffer<Material> ms = ResourceDescriptorHeap[g_frame.materials]; const uint flags = customId(ms[s.material].flags); Surface q = (Surface)0; q.position = float3(i.world, 0); q.normal = q.geoNormal = float3(0, 0, 1); q.baseColor = c.rgb; q.roughness = 1; q.alpha = c.a; q.frontFace = true; SurfaceInput n = (SurfaceInput)0; n.uv = (i.uv - min(s.uv0, s.uv1)) / max(abs(s.uv1 - s.uv0), 1e-6); n.position = n.objectPosition = float3(i.world, 0); n.normal = n.geoNormal = n.viewDir = float3(0, 0, 1); n.tangent = float4(1, 0, 0, 1); n.uvDx = ddx(n.uv); n.uvDy = ddy(n.uv); n.uvSize = max(length(n.uvDx), length(n.uvDy)); n.posDx = ddx(n.position); n.posDy = ddy(n.position); n.pixelSize = length(n.posDx); n.primary = true; n.material = s.material; n.time = g_frame.prevCameraPos.w; c.a = customAlpha(flags, c.a, n); customSurface(flags, q, n); c.rgb = q.baseColor; glow += q.emissive; }
#endif
}
Out psMain(V i) {
    Sprite2D s; float4 c; float3 glow; shade(i, s, c, glow); if (c.a < 0.002) discard; float2 n = 0; if (s.normal != NO_INDEX) { const float2 q = sampleSprite(s, i.uv, s.normal, (s.flags & 4) != 0).xy * 2 - 1; const float2 ax = normalize(s.ax), ay = normalize(s.ay); n = ax * q.x + ay * q.y; }
    const float keep = s.flags & 8 ? 0 : c.a; Out o; const bool lit = (s.flags & 1) != 0; o.lit = float4(lit ? c.rgb * c.a : 0, keep); o.glow = float4((glow + (lit ? 0 : c.rgb)) * c.a, keep); o.normal = float4(n * keep, 0, keep); return o;
}
struct Out2 { float4 emission : SV_Target0; float4 color : SV_Target1; };
Out2 psScene(V i) { Sprite2D s; float4 c; float3 glow; shade(i, s, c, glow); if (c.a < 0.35) discard; Out2 o; const float solid = s.flags & 2 ? 1 : 0; o.emission = float4(glow + (s.flags & 1 ? 0 : c.rgb * (s.emissive > 0)), solid); o.color = float4(c.rgb, 1); return o; }

// ---- distance field by jump flooding ----
// Two at once: xy = the nearest thing that glows or blocks, zw = the nearest that blocks light
[numthreads(8, 8, 1)] void seed(uint2 px : SV_DispatchThreadID) { Texture2D<float4> s = ResourceDescriptorHeap[g.a]; RWTexture2D<uint4> o = ResourceDescriptorHeap[g.b]; if (any(px >= uint2(g.p.xy))) return; const float4 c = s[px]; const bool solid = c.a > 0.5; o[px] = uint4(solid || max3(c.rgb) > 0.004 ? px + 1 : 0, solid ? px + 1 : 0); }
[numthreads(8, 8, 1)] void jump(uint2 px : SV_DispatchThreadID) {
    if (any(px >= uint2(g.p.xy))) return; Texture2D<uint4> s = ResourceDescriptorHeap[g.a]; RWTexture2D<uint4> o = ResourceDescriptorHeap[g.b]; uint4 best = 0; float2 d = 1e30; const int k = int(g.c); for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { const int2 q = int2(px) + int2(x, y) * k; if (any(q < 0) || any(q >= int2(g.p.xy))) continue; const uint4 v = s[q]; if (!v.x) continue; const float4 e = float4(v) - 1 - float4(px, px); const float2 l = float2(dot(e.xy, e.xy), v.z ? dot(e.zw, e.zw) : 1e30); if (l.x < d.x) d.x = l.x, best.xy = v.xy; if (l.y < d.y) d.y = l.y, best.zw = v.zw; } o[px] = best;
}
[numthreads(8, 8, 1)] void distances(uint2 px : SV_DispatchThreadID) { if (any(px >= uint2(g.p.xy))) return; Texture2D<uint4> s = ResourceDescriptorHeap[g.a]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.b]; const uint4 v = s[px]; o[px] = float2(v.x ? length(float2(v.xy) - 1 - float2(px)) : 4096, v.z ? length(float2(v.zw) - 1 - float2(px)) : 4096); }

// ---- lights ----
float field(View2D w, float2 p) { Texture2D<float2> t = ResourceDescriptorHeap[w.sdf]; return t.SampleLevel(s_clamp, p / w.regionSize, 0).x; }
float solidField(View2D w, float2 p) { Texture2D<float2> t = ResourceDescriptorHeap[w.sdf]; return t.SampleLevel(s_clamp, p / w.regionSize, 0).y; }
float shadow(View2D w, float2 a, float2 b, float size, float depth) { // positions in texels of the field; light passes through what it falls on, up to depth
    const float2 way = b - a; const float len = length(way); if (len < 1.5) return 1; const float2 d = way / len; float t = 0, res = 1;
    if (solidField(w, a) < 0.75) { for (uint i = 0; i < 24 && t < len; i++) { t += 1 + i * 0.35; if (solidField(w, a + d * t) > 0.75) break; } res = exp(-max(t - 2, 0) / max(depth, 0.01)); if (res < 0.01) return 0; t += 1; }
    for (uint i = 0; i < 40 && t < len - 1; i++) { const float2 p = a + d * t; const float h = solidField(w, p); if (h < 0.6) return 0; res = min(res, 0.25 + h * len / max(size * t, 1e-3)); t += max(h * 0.9, 1); } return saturate(res);
}
float3 lightAt(View2D w, Light2D l, float2 p, float2 n, bool shadows) {
    const float2 v = l.pos - p; const float d2 = dot(v, v); if (d2 >= l.radius * l.radius) return 0; const float x = sqrt(d2) / l.radius; float f = (1 - x * x); f = f * f / (1 + 6 * x * x); const float d = max(sqrt(d2), 1e-4); if (l.cosOut > -1) f *= smoothstep(l.cosOut, l.cosIn, dot(-v / d, l.dir)); if (f <= 0) return 0;
    if (any(n != 0)) { const float3 N = float3(n, sqrt(saturate(1 - dot(n, n)))), L = normalize(float3(v, l.height)); f *= min(saturate(dot(N, L)) / max(L.z, 0.35), 2.5); }
    if (shadows && l.shadow) f *= shadow(w, (p - w.regionMin) / w.regionTexel, (l.pos - w.regionMin) / w.regionTexel, l.size / abs(w.regionTexel.x), l.depth / abs(w.regionTexel.x)); return l.color * f;
}
// What the solid things send back: their glow and the light on them, with the global light of the last frame for further bounces
[numthreads(8, 8, 1)] void emission(uint2 px : SV_DispatchThreadID) {
    const View2D w = view(); if (any(px >= uint2(w.regionSize))) return; Texture2D<float4> s = ResourceDescriptorHeap[w.scene], col = ResourceDescriptorHeap[w.sceneColor]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; const float4 e = s[px]; float3 c = e.rgb;
    if (e.a > 0.5 && w.bounce > 0) { const float2 p = w.regionMin + (px + 0.5) * w.regionTexel; StructuredBuffer<Light2D> ls = ResourceDescriptorHeap[w.lights]; float3 l = 0; for (uint i = 0; i < min(w.lightCount, 64); i++) l += lightAt(w, ls[i], p, 0, true); if (w.prevGi != NO_INDEX) { const float2 q = (p - w.prevRegion.xy) / w.prevRegion.zw; if (all(q > 0) && all(q < 1)) { Texture2D<float4> t = ResourceDescriptorHeap[w.prevGi]; l += t.SampleLevel(s_clamp, q, 0).rgb; } } c += l * col[px].rgb * w.bounce; }
    o[px] = float4(min(c, 100), e.a);
}
// ---- radiance cascades: cascade i has probes every 2 * 2^i texels with 4^(i+1) directions; one tile per direction ----
// Directions, positions and lengths change every frame; the mean over time has no rings
[numthreads(8, 8, 1)] void cascade(uint2 px : SV_DispatchThreadID) { // a = level, b = output, c = level above or none
    const View2D w = view(); if (any(px >= uint2(w.regionSize))) return; const uint side = 2u << g.a; const uint2 probes = uint2(w.regionSize) / side, tile = px / probes, q = px % probes; const uint dir = tile.y * side + tile.x, dirs = side * side; const float spacing = float(side), angle = (dir + g.p.z) / dirs * 2 * PI; const float2 d = float2(cos(angle), sin(angle)), shift = float2(asfloat(g.e), asfloat(g.f)), at = (q + shift) * spacing; const float first = 3 + 2.5 * g.p.z;
    const float p4 = float(dirs / 4), from = first * (p4 - 1) / 3, to = first * (p4 * 4 - 1) / 3; float t = from; float3 light = 0; bool hit = false; Texture2D<float4> e = ResourceDescriptorHeap[w.emission]; const bool inside = g.a == 0 && solidField(w, at) < 0.75;
    if (!inside) for (uint i = 0; i < 28 && t < to; i++) { const float2 p = at + d * t; if (any(p < 0) || any(p >= w.regionSize)) break; const float h = field(w, p); if (h < 0.75) { light = e.SampleLevel(s_point, p / w.regionSize, 0).rgb; hit = true; break; } t += max(h - 0.25, 0.75); }
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; if (!hit) { if (g.c == NO_INDEX) light = w.ambient; else { Texture2D<float4> up = ResourceDescriptorHeap[g.c]; const uint s2 = side * 2; const float2 n2 = float2(uint2(w.regionSize) / s2), c = clamp(at / float(s2) - shift + 0.5, 0.5, n2 - 0.5); for (uint k = 0; k < 4; k++) { const uint u = dir * 4 + k; light += up.SampleLevel(s_clamp, (float2(u % s2, u / s2) * n2 + c) / w.regionSize, 0).rgb * 0.25; } } } o[px] = float4(light, 1);
}
[numthreads(8, 8, 1)] void gather(uint2 px : SV_DispatchThreadID) { // mean of the four directions, slightly blurred, smoothed over time. Solid things get the light around them, less the deeper inside
    const View2D w = view(); const float2 n = w.regionSize / 2; if (any(px >= uint2(n))) return; Texture2D<float4> c = ResourceDescriptorHeap[g.a]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; const float2 at = px * 2 + 1; float3 s = 0; float k = 0;
    if (solidField(w, at) < 0.75) { for (uint i = 0; i < 12; i++) { const float a = (i + g.p.z) / 12 * 2 * PI; const float2 d = float2(cos(a), sin(a)); for (float t = 2; t < g.p.w * 4; t = t * 1.5 + 1) { const float2 p = at + d * t; if (any(p < 0) || any(p >= w.regionSize)) break; if (solidField(w, p) > 1.5) { const int2 q = int2(p / 2); float3 l = 0; for (uint e = 0; e < 4; e++) l += c[q + int2(e % 2, e / 2) * int2(n)].rgb; s += l * exp(-t / g.p.w) / 4; break; } } } k = 6; }
    else for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) { const int2 q = clamp(int2(px) + int2(x, y), 0, int2(n) - 1); if (solidField(w, q * 2 + 1) < 0.75) continue; const float f = exp(-0.35 * (x * x + y * y)); for (uint d = 0; d < 4; d++) s += c[q + int2(d % 2, d / 2) * int2(n)].rgb * f; k += f * 4; }
    s /= max(k, 1e-3); if (w.prevGi != NO_INDEX) { const float2 q = (w.regionMin + at * w.regionTexel - w.prevRegion.xy) / w.prevRegion.zw; if (all(q > 0) && all(q < 1)) { Texture2D<float4> h = ResourceDescriptorHeap[w.prevGi]; s = lerp(h.SampleLevel(s_clamp, q, 0).rgb, s, asfloat(g.d)); } } o[px] = float4(s, 1);
}
#define MAX_TILE 48
groupshared uint gs_count; groupshared uint gs_list[MAX_TILE];
[numthreads(16, 16, 1)] void compose(uint2 px : SV_DispatchThreadID, uint2 gid : SV_GroupID, uint gi : SV_GroupIndex) {
    const View2D w = view(); StructuredBuffer<Light2D> ls = ResourceDescriptorHeap[w.lights]; const float2 unit = w.extent * 2 / w.lowSize * float2(1, -1), org = w.center + w.extent * float2(-1, 1), scale = w.lowSize / w.size; if (gi == 0) gs_count = 0; GroupMemoryBarrierWithGroupSync();
    { const float2 a = org + float2(gid * 16) * scale * unit, b = org + float2(gid * 16 + 16) * scale * unit, lo = min(a, b) - abs(unit), hi = max(a, b) + abs(unit); for (uint i = gi; i < min(w.lightCount, 4096); i += 256) { const float2 d = max(max(lo - ls[i].pos, ls[i].pos - hi), 0); if (dot(d, d) < ls[i].radius * ls[i].radius) { uint k; InterlockedAdd(gs_count, 1, k); if (k < MAX_TILE) gs_list[k] = i; } } } GroupMemoryBarrierWithGroupSync(); if (any(px >= uint2(w.size))) return;
    const uint2 q = min(uint2((px + 0.5) * scale), uint2(w.lowSize) - 1); const float2 p = org + (q + 0.5) * unit; Texture2D<float4> litT = ResourceDescriptorHeap[w.lit], glowT = ResourceDescriptorHeap[w.glow], normalT = ResourceDescriptorHeap[w.normal]; const float4 a = litT[q], b = glowT[q]; float3 l = w.ambient;
    if (w.giTex != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[w.giTex]; l = t.SampleLevel(s_clamp, (p - w.regionMin) / w.regionTexel / w.regionSize, 0).rgb * w.gi; } if (any(a.rgb > 0)) { const float2 n = normalT[q].xy; for (uint i = 0; i < min(gs_count, MAX_TILE); i++) l += lightAt(w, ls[gs_list[i]], p, n, true); }
    RWTexture2D<float4> o = ResourceDescriptorHeap[w.output]; o[px] = float4(w.background * (1 - a.a) + a.rgb * l + b.rgb, 1);
}
