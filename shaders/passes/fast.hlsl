// lighting = Fast: shadow maps for the sun and the lamps, and one ray for a reflection. The light of the surroundings is the same as with lighting = RayTraced (passes/gather.hlsl). Output like passes/lighting.hlsl.
#include "include/fast.hlsl"
#include "include/light.hlsl"
#include "include/cache.hlsl"
#ifdef RAYS
#include "include/path.hlsl"
#endif
struct Push { uint albedo, normal, material, depth, outA, outB, occlusion, lightTiles; uint previous, prevDepth, vis, visible, behind, behindDepth, emissive, gatherD, gatherS, few; };
ConstantBuffer<Push> g : register(b0);
float ign(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }

[numthreads(1, 1, 1)] void sh() { // the upper half of the sky, projected on 9 functions
    RWStructuredBuffer<float4> o = ResourceDescriptorHeap[g.outA]; float3 c[9]; uint i; for (i = 0; i < 9; i++) c[i] = 0; const uint N = 192;
    for (i = 0; i < N; i++) { const float y = (i + 0.5) / N, r = sqrt(1 - y * y), a = i * 2.39996323; const float3 d = float3(r * cos(a), y, r * sin(a)), L = skyRadiance(d, 4) * (2 * PI / N); c[0] += L * 0.282095; c[1] += L * 0.488603 * d.y; c[2] += L * 0.488603 * d.z; c[3] += L * 0.488603 * d.x; c[4] += L * 1.092548 * d.x * d.y; c[5] += L * 1.092548 * d.y * d.z; c[6] += L * 0.315392 * (3 * d.z * d.z - 1); c[7] += L * 1.092548 * d.x * d.z; c[8] += L * 0.546274 * (d.x * d.x - d.y * d.y); }
    for (i = 0; i < 9; i++) o[i] = float4(c[i], 0);
}

// What of the sun arrives
[numthreads(8, 8, 1)] void occlusion(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.outA]; const float depth = dT[px]; if (depth <= 0) { o[px] = float2(1, -1); return; }
    Texture2D<float4> nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float3 gn = octDecode(nT[px].zw); const float side = dot(gn, g_frame.sunDirection.xyz); float ior, leaf; const float4 m = mT[px]; unpackIor(m.w, m.y, ior, leaf);
    if (!sunEnabled() || (side <= 0 && leaf <= 0)) { o[px] = float2(0, -1); return; } const float turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)); const float3 p = worldFromDepth(px, depth), l = g_frame.sunDirection.xyz, n = side > 0 ? gn : -gn;
    { // what is smaller than a texel of the shadow maps, like blades of grass: a short way through the picture
        const float2 size = float2(g_frame.renderW, g_frame.renderH); const float reach = min(0.12 + 0.05 * depth, 0.8), pixel = depth * g_frame.pixelSpread; const float3 from = p + n * (0.002 + pixel); const uint N = 12; float a = 0;
        for (uint i = 0; i < N; i++) { const float b = reach * pow((i + turn) / N, 1.5) + pixel; const float4 q = mul(g_frame.worldToClipNoJitter, float4(from + l * b, 1)); const float2 t = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5) * size; if (q.w <= 0 || any(t < 0) || any(t >= size)) break; const int2 at = int2(t); if (all(at == int2(px))) continue; const float z = dT[at]; if (z > 0 && q.w > z + 0.003 + pixel && q.w < z + 0.02 + (b - a) + pixel * 2) { o[px] = float2(0, b); return; } a = b; }
    }
    float far; const float lit = sunShadow(p, n, turn, far); o[px] = float2(lit, lit < 1 ? far : 0);
}
void lamps(uint2 px, Surface s, float3 v, float turn, inout float3 diffuse, inout float3 specular) {
    if (g_frame.lightCount == 0) return; Rng rng = makeRng(px, g_frame.frameIndex, 11); 
#ifdef RAYS
    const bool all = g_frame.lightCount <= 12 && g_frame.meshLightCount == 0;
    const uint n = all ? g_frame.lightCount : 5;
#else
    const bool all = g_frame.lightCount <= 12; const uint n = all ? g_frame.lightCount : LIGHT_TILE_SLOTS; StructuredBuffer<uint4> tiles = ResourceDescriptorHeap[g.lightTiles]; const uint tile = (px.y / 16 * lightTilesX() + px.x / 16) * LIGHT_TILE_SLOTS;
#endif
    for (uint i = 0; i < n; i++) {
        LightPick k; if (all) { k.light = i; k.prim = 0; k.invPdf = 1; k.L = loadLight(i); } 
#ifdef RAYS
        else { k = pickTileLight(g.lightTiles, px, rng); k.invPdf /= n; }
#else
        else { k.light = tiles[tile + i].x; if (k.light == NO_INDEX) break; k.prim = 0; k.invPdf = 1; k.L = loadLight(k.light); }
        if (!asLamp(k.L)) continue;
#endif
        if (!lightMatters(k.L, s.position, s.normal, v, max3(s.f0()), sq(s.roughness))) continue;
        const LightSample ls = sampleLight(k.L, k.prim, s.position, 
#ifdef RAYS
            all ? 0 : rng.next2()
#else
            0
#endif
            ); const BrdfEval b = evalBrdf(s, v, ls.dir); const float3 e = ls.irradiance * k.invPdf; 
#ifdef RAYS
        const float lit = max3(b.diffuse + b.specular) * max3(e) * g_frame.exposure > 0.003 && !traceShadow(offsetRay(s.position, s.geoNormal), ls.dir, ls.dist * 0.999, turn) ? 1 : 0;
#else
        const float lit = max3(b.diffuse + b.specular) <= 0 ? 0 : hasLampShadow(k.light) ? lampShadow(k.light, s.position, dot(ls.dir, s.geoNormal) < 0 ? -s.geoNormal : s.geoNormal, turn) : traceShadow(offsetRay(s.position, dot(ls.dir, s.geoNormal) < 0 ? -s.geoNormal : s.geoNormal), ls.dir, ls.dist * 0.999 - k.L.radius, turn) ? 0 : 1; // only the four most important lamps have shadow maps
#endif
        diffuse += b.diffuse * lit * e; specular += b.specular * e * lit;
    }
}
bool lastUv(Texture2D<float> dT, float2 uv, out float2 last) { const float4 q = mul(g_frame.prevWorldToClipNoJitter, float4(g_frame.cameraPos.xyz + primaryRay(uv) * dT[uint2(uv * float2(g_frame.renderW, g_frame.renderH))], 1)); last = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); return q.w > 0 && all(last > 0) && all(last < 1); } // where the picture before showed this place
Surface loadSurface(uint2 px, float depth) {
    Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float4 a = aT[px], n = nT[px], m = mT[px];
    Surface s; s.position = worldFromDepth(px, depth); s.normal = octDecode(n.xy); s.geoNormal = octDecode(n.zw); s.baseColor = a.rgb * a.rgb; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; unpackIor(m.w, m.y, s.ior, s.translucency); s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true; return s;
}
#ifndef RAYS
float3 mirrored(float3 v, float3 n, float3 gn) { const float3 r = reflect(v, n); const float k = dot(r, gn); return k < 0.02 ? normalize(r + gn * (0.02 - 2 * min(k, 0))) : r; }
#endif
// What a surface sees in direction d. unknown: light of places that nobody has looked at yet
float3 mirror(uint2 px, Surface s, float3 d, float rough, float turn, float3 unknown) {
    const float3 from = offsetRay(s.position, s.geoNormal); const Hit h = traceClosest(from, d, FLT_BIG, turn, RAYMASK_VISIBLE); if (!h.valid) return skyRadiance(d, rough * 5); const float3 p = from + d * h.t;
    if (g.previous != NO_INDEX) { // the last picture, where it shows the same place
        const float4 q = mul(g_frame.prevWorldToClipNoJitter, float4(p, 1)); const float2 uv = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5), rim = min(uv, 1 - uv); if (q.w > g_frame.cameraPos.w && all(rim > 0.002)) { Texture2D<float> zT = ResourceDescriptorHeap[g.prevDepth]; const float z = zT[uint2(uv * float2(g_frame.renderW, g_frame.renderH))]; if (z > 0 && abs(z - q.w) < 0.01 * q.w + 0.02) { Texture2D<float4> t = ResourceDescriptorHeap[g.previous]; return min(t.SampleLevel(s_clamp, uv, 0).rgb, 300) / max(g_frame.prevExposure, 1e-9); } }
    }
    const Surface o = surfaceFromHit(h.instance, h.geometry, h.prim, h.bary, d, h.t * (g_frame.pixelSpread + rough * 0.5)); if (o.flags & MAT_UNLIT) return o.baseColor + o.emissive; Rng rng = makeRng(px, g_frame.frameIndex, 23); const float4 c = cacheLookup(o.position, (o.flags & SURF_LOOSE) ? 0 : o.geoNormal, rng); return o.emissive + (o.diffuseAlbedo() + specularAlbedo(o.f0(), 0.5, o.roughness)) * (c.w > 0 ? c.rgb : unknown * 0.5);
}
[numthreads(8, 8, 1)] void shade(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outA], oS = ResourceDescriptorHeap[g.outB]; const float depth = dT[px]; if (depth <= 0) { oD[px] = 0; oS[px] = 0; return; }
    const Surface s = loadSurface(px, depth); const float3 v = normalize(g_frame.cameraPos.xyz - s.position); const float nv = max(dot(s.normal, v), 1e-3), turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)); float3 diffuse = 0, specular = 0; const float3 specA = max(specularAlbedo(s.f0(), nv, s.roughness), 0.02);
    lamps(px, s, v, turn, diffuse, specular);
    { // reflections: one ray. What it hits has the light of the last picture if that has shown it, otherwise that of the radiance cache. The probes add the light of the surroundings on matt surfaces (passes/gather.hlsl, compose.hlsl)
        Texture2D<float4> gS = ResourceDescriptorHeap[g.gatherS]; float3 L = gS[px].rgb / g_frame.exposure; const float sharp = 1 - smoothstep(0.25, 0.45, s.roughness); const bool coat = s.clearcoat > 0;
        if (sharp > 0 || coat) { const float3 q = mirror(px, s, mirrored(-v, sharp > 0 ? s.normal : s.geoNormal, s.geoNormal), sharp > 0 ? s.roughness : 0.05, turn, L); L = lerp(L, q, sharp); if (coat) specular += q * fresnel(0.04, saturate(dot(s.geoNormal, v))).x * s.clearcoat; } specular += L * specA;
    }
    oD[px] = float4(toHalf(diffuse), 0); oS[px] = float4(toHalf(specular / lerp(specA, 1, s.transmission)), 1);
}

// Water and glass, over the finished picture of what lies behind. Three steps: `glassLight` finds out what the glass itself shows, its mirror image and the light on it, with one ray each. `glassSteady` averages both over the last
// frames and the pixels around, each in its own way: the light stays on the glass, the mirror image lies behind it. `glass` puts everything together. 
struct Glass { Surface s; float depth; float3 position, ray, v; Material mat; Instance inst; bool veil, pane, clear; float F, nv; float3 fade; };
bool loadGlass(uint2 px, out Glass o) {
    o = (Glass)0; Texture2D<uint> visT = ResourceDescriptorHeap[g.vis]; const uint id = visT[px]; if (id == 0) return false; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; o.depth = dT[px]; o.s = loadSurface(px, o.depth); o.position = o.s.position; o.ray = g_frame.cameraPos.xyz - o.position; o.v = normalize(o.ray); o.nv = max(dot(o.s.normal, o.v), 1e-3);
    StructuredBuffer<uint2> list = ResourceDescriptorHeap[g.visible]; const uint2 w = list[(id - 1) >> 7]; o.inst = loadInstance(w.x); const Mesh m = loadMesh(o.inst.mesh); ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(m.buffer)]; o.mat = loadMaterial(materialIndex(o.inst, loadGeometry(m.geometryOffset + (b.Load<Meshlet>(m.meshletOffset + w.y * 32).counts >> 16)))); o.fade = float3(o.mat.attenuationR, o.mat.attenuationG, o.mat.attenuationB);
    o.veil = o.mat.flags & MAT_VEIL; o.pane = (o.inst.flags & INST_PANE) && max3(o.fade) <= 0; o.clear = o.veil || o.pane; o.F = fresnelDielectric(o.nv, 1 / max(o.s.ior, 1.01)); return true;
}
float2 pixelOf(float4x4 m, float3 p) { const float4 q = mul(m, float4(p, 1)); return float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5) * float2(g_frame.renderW, g_frame.renderH); }

// How much of its mirror image a clear pane shows. Looked at from the front it is a few percent: then one pixel of four looks for it in every frame, `glassSteady` has the others from the frames before
float mirrorShare(Glass o) { return o.veil ? (1 - o.s.transmission) * max3(specularAlbedo(o.s.f0(), o.nv, o.s.roughness)) * (1 - smoothstep(0.3, 0.8, o.s.roughness)) : o.F; }
// outA: the mirror image, w = how far away it is (negative: water, which looks different in every frame; 0: not looked for in this frame). Called twice: for every pixel, and with `few` = 1 for one of every four (all lanes busy)
[numthreads(8, 8, 1)] void glassMirror(uint2 px : SV_DispatchThreadID) {
    const bool few = g.few == 1; const uint f = g_frame.frameIndex; if (few) px = px * 2 + (uint2(f ^ f >> 1, f) & 1); if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA]; Glass o; if (!loadGlass(px, o)) { if (!few) oA[px] = 0; return; }
    if ((o.clear && mirrorShare(o) < 0.1) != few) { if (!few) oA[px] = 0; return; }
    Texture2D<float4> back = ResourceDescriptorHeap[g.behind]; Texture2D<float> bT = ResourceDescriptorHeap[g.behindDepth]; const Surface s = o.s; const float3 v = o.v; const float2 size = float2(g_frame.renderW, g_frame.renderH); const float turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)), E = g_frame.exposure;
    const float3 d = reflect(-v, s.normal), up = d.y < 0.02 && s.geoNormal.y > 0.9 ? normalize(float3(d.x, 0.02 - d.y * 0.5, d.z)) : d; float3 L = 0; float2 hit; float far = 1000; const bool seen = screenRay(bT, s.position + s.geoNormal * 0.02, up, turn, 20, 45, hit); const float2 rim = min(hit, 1 - hit); const float known = seen ? saturate(min(rim.x, rim.y) * 10) : 0;
#ifdef RAYS
    if (known < 1) { Rng rng = makeRng(px, g_frame.frameIndex, 21); Path p; p.origin = offsetRay(s.position, s.geoNormal); p.dir = up; p.T = 1; p.cone = o.depth * g_frame.pixelSpread; p.spread = g_frame.pixelSpread; p.stage = STAGE_FOLLOW; p.inside = false; p.smooth = true; // like any other mirror; what the cache does not know yet it learns here
        L = clampFirefly(tracePath(p, pcg(px.x / 8 + pcg(px.y / 8 + pcg(g_frame.frameIndex))) & 15, rng, far), 400); if (far <= 0) far = 1000; }
#else
    { Rng rng = makeRng(px, g_frame.frameIndex, 21); const float3 from = offsetRay(s.position, s.geoNormal); const Hit h = traceClosest(from, up, FLT_BIG, turn, RAYMASK_SCATTER); // colour and light of what it hits come from the radiance cache
        if (!h.valid) L = skyRadiance(up); else { far = h.t; float3 n, a, glow, through; uint flags, cell; hitPlace(h.instance, h.geometry, h.prim, up, n, flags, through); const float4 c = cacheLookup(from + up * h.t, n, rng, cell); L = c.w > 0 && cacheColor(cell, a, glow) ? a * c.rgb + glow : ambientLight(n, 0.6) * float3(0.13, 0.15, 0.07); } }
#endif
    if (known > 0) { L = lerp(L, back.SampleLevel(s_clamp, hit, 0).rgb / E, known); const uint2 at = uint2(hit * size); far = lerp(far, distance(worldFromDepth(at, bT[at]), s.position), known); }
    oA[px] = float4(min(finite3(L) * E, 60000), o.clear ? clamp(far, 0.01, 1000) : -1);
}
// outB: the light on the glass, w = depth
[numthreads(8, 8, 1)] void glassLight(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; RWTexture2D<float4> oB = ResourceDescriptorHeap[g.outB]; Glass o; if (!loadGlass(px, o)) { oB[px] = 0; return; }
    Texture2D<float4> back = ResourceDescriptorHeap[g.behind]; Texture2D<float> bT = ResourceDescriptorHeap[g.behindDepth]; const Surface s = o.s; const float3 v = o.v; const float2 size = float2(g_frame.renderW, g_frame.renderH); const float turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)), E = g_frame.exposure;
#ifdef RAYS
    const float sun = sunEnabled() && dot(s.geoNormal, g_frame.sunDirection.xyz) > 0 && !traceShadow(offsetRay(s.position, s.geoNormal), sunDirectionSample(float2(turn, frac(turn * 7.13))), FLT_BIG, 0.5) ? 1 : 0;
#else
    const float sun = sunEnabled() ? sunShadow(s.position, s.geoNormal, turn) : 0;
#endif
    const BrdfEval k = evalBrdf(s, v, g_frame.sunDirection.xyz); float3 glint = k.specular * g_frame.sunColor.rgb * sun, diffuse = 0; Surface matt = s; matt.transmission = 0; lamps(px, matt, v, turn, diffuse, glint); const float nl = saturate(dot(s.normal, g_frame.sunDirection.xyz)); float3 around = ambientLight(s.normal, traceRoof(s.position) ? 0.2 : 1);
    if (o.veil) { if (all((px + g_frame.frameIndex * uint2(1, 3)) % 4 == 0)) cacheAsk(s.position, s.geoNormal, matt.diffuseAlbedo()); const float4 c = cacheSmooth(s.position, s.geoNormal); around = lerp(around + diffuse, c.rgb, c.w); diffuse = 0; /* the lamps are in there already */ }
    diffuse += nl * INV_PI * g_frame.sunColor.rgb * sun + around; glint = min(glint, 400 / E); const float3 rest = (1 - s.transmission) * (o.veil ? matt.diffuseAlbedo() * diffuse * (1 - o.F) + glint : diffuse * s.baseColor * (1 - o.F)) + (o.veil ? 0 : glint);
    oB[px] = float4(min(finite3(rest) * E, 60000), o.depth);
}
// gatherD, gatherS: what glassLight has found; previous, prevDepth: the results of the last frame. outA: mirror image, w = number of frames; outB: light on the glass, w = depth
[numthreads(8, 8, 1)] void glassSteady(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (px.x >= uint(size.x) || px.y >= uint(size.y)) return; Texture2D<float4> aT = ResourceDescriptorHeap[g.gatherD], bT = ResourceDescriptorHeap[g.gatherS], nT = ResourceDescriptorHeap[g.normal]; RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA], oB = ResourceDescriptorHeap[g.outB];
    float4 a = aT[px]; const float4 b = bT[px]; const bool looked = a.w != 0; if (b.w <= 0) { oA[px] = oB[px] = 0; return; } if (a.w < 0) { oA[px] = float4(a.rgb, 1); oB[px] = b; return; } const float depth = b.w; const float3 P = worldFromDepth(px, depth), G = octDecode(nT[px].zw); const float thick = 0.01 + 0.01 * depth;
    float3 sum = 0, m1 = 0, m2 = 0, r1 = 0, r2 = 0, q1 = 0, q2 = 0; float4 fill = 0; float w = 0, many = 0, few = 0, some = 0, wf = 0; for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++) { const int2 t = int2(px) + int2(x, y); if (any(t < 0) || any(t >= size)) continue; const float4 q = bT[t]; if (q.w <= 0 || abs(dot(worldFromDepth(t, q.w) - P, G)) > thick) continue; const float k = exp2(-0.25 * (x * x + y * y)); sum += q.rgb * k; w += k; m1 += q.rgb; m2 += q.rgb * q.rgb; many++; if (abs(x) < 3 && abs(y) < 3) { const float4 e = aT[t]; if (e.w <= 0) continue; const float j = exp2(-(x * x + y * y)); fill += e * j; wf += j; q1 += e.rgb; q2 += e.rgb * e.rgb; some++; if (abs(x) < 2 && abs(y) < 2) { r1 += e.rgb; r2 += e.rgb * e.rgb; few++; } } }
    const bool sparse = few < 5; if (sparse) { r1 = q1; r2 = q2; few = some; } if (!looked) a = fill / max(wf, 1e-6); const float3 rest = sum / max(w, 1e-6); m1 /= max(many, 1); r1 /= max(few, 1); const float3 devB = sqrt(max(m2 / max(many, 1) - m1 * m1, 0)), devA = sqrt(max(r2 / max(few, 1) - r1 * r1, 0)); float4 A = float4(a.rgb, 1); float3 B = rest;
    if (g.previous != NO_INDEX && g_frame.historyValid) {
        Texture2D<float4> hA = ResourceDescriptorHeap[g.previous], hB = ResourceDescriptorHeap[g.prevDepth]; const float toNow = g_frame.exposure / g_frame.prevExposure, expected = lastDepth(px, P); const float3 image = P + normalize(P - g_frame.cameraPos.xyz) * a.w;
        const float2 from[2] = {float2(px) + pixelOf(g_frame.prevWorldToClipNoJitter, lastPlace(px, P)) - pixelOf(g_frame.worldToClipNoJitter, P), float2(px) + pixelOf(g_frame.prevWorldToClipNoJitter, lastPlace(px, image)) - pixelOf(g_frame.worldToClipNoJitter, image)}; float3 light = 0, mirror = 0; float n = 0, w0 = 0, w1 = 0;
        for (uint k = 0; k < 8; k++) { const float2 q = from[k >> 2]; const int2 c = int2(floor(q)), e = int2(k & 1, k >> 1 & 1), t = c + e; if (any(t < 0) || any(t >= size)) continue; const float2 f = q - c; const float v = (e.x ? f.x : 1 - f.x) * (e.y ? f.y : 1 - f.y); const float4 o = hB[t]; if (o.w <= 0 || abs(o.w - expected) > (k < 4 ? 0.03 : 0.2) * expected + 0.03) continue; const float4 h = hA[t]; if (k < 4) { light += o.rgb * v; n += h.w * v; w0 += v; } else { mirror += h.rgb * v; w1 += v; } }
        if (w0 > 0.05) { n = min(n / w0 + 1, 32); const float3 room = 2 * devB + 0.1 * m1; B = lerp(clamp(light / w0 * toNow, m1 - room, m1 + room), rest, 1 / n); A.w = n; }
        if (w1 > 0.05) { const float3 room = few > 0 ? 1.5 * devA + 0.05 * r1 : 1e6; A.rgb = lerp(clamp(mirror / w1 * toNow, r1 - room, r1 + room), a.rgb, !sparse ? 1 / clamp(A.w, 1, 4) : looked ? 1 / clamp(A.w, 1, 2.5) : 1 / clamp(A.w * 2, 1, 16)); /* hardly any noise in it, and every look into the last picture blurs it a little */ }
    }
    oA[px] = float4(toHalf(A.rgb), A.w); oB[px] = float4(toHalf(B), depth);
}
[numthreads(8, 8, 1)] void glass(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float4> back = ResourceDescriptorHeap[g.behind]; RWTexture2D<float4> out4 = ResourceDescriptorHeap[g.outA]; Glass o; if (!loadGlass(px, o)) { out4[px] = back[px]; return; }
    Texture2D<float> bT = ResourceDescriptorHeap[g.behindDepth]; const Surface s = o.s; const float2 size = float2(g_frame.renderW, g_frame.renderH); const float E = g_frame.exposure, cosv = 1 / length(primaryRay(pixelUv(px))); const float3 r = refract(-o.v, s.normal, 1 / max(s.ior, 1.01));
    float2 uv = (float2(px) + 0.5) / size; float z = bT[px]; const float gap = z > 0 ? (z - o.depth) / cosv : 50, go = o.pane ? 0 : min(gap * 0.8, 1.5); /* light leaves a pane in the direction it came from */ const float4 q = mul(g_frame.worldToClipNoJitter, float4(s.position + r * go, 1)); const float2 t = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); if (go > 0 && all(t > 0) && all(t < 1)) { const float z2 = bT[uint2(t * size)]; if (z2 <= 0 || z2 > o.depth) { uv = t; z = z2; } }
    const float path = z > 0 ? min((z - o.depth) / cosv, 50) : 50; const float3 through = o.veil ? back[px].rgb / E : back.SampleLevel(s_clamp, uv, 0).rgb / E * s.baseColor * exp(-o.fade * min(path, 12)); Texture2D<float4> aT = ResourceDescriptorHeap[g.gatherD], rT = ResourceDescriptorHeap[g.gatherS]; const float3 L = aT[px].rgb / E, rest = rT[px].rgb / E;
    float3 c = o.veil ? through * s.transmission + rest + (1 - s.transmission) * L * specularAlbedo(s.f0(), o.nv, s.roughness) * (1 - smoothstep(0.3, 0.8, s.roughness)) /* as much of it is there as its alpha says, its reflections too */ : through * s.transmission * (1 - o.F) + rest + L * o.F;
    if (g.emissive != NO_INDEX) { Texture2D<float3> eT = ResourceDescriptorHeap[g.emissive]; c += eT[px]; } out4[px] = float4(min(finite3(applyFog(c, -o.v, length(o.ray))) * E, 60000), 1);
}
