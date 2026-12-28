// Ray traced lighting: sun shadows, ReSTIR direct light sampling and one traced bounce that ends in the radiance cache.
// Every kind of ray is traced from exactly one place in the code. Calling the tracing functions from several places inlines a copy for each
// call; that made a shader seven times the size of the reference path tracer, and it hung the GPU (see include/rt.hlsl).
// Output is demodulated: diffuse excludes the albedo, specular excludes the specular albedo. w = hit distance.
#include "include/light.hlsl"
#include "include/path.hlsl"
struct Push { uint albedo, normal, material, depth, motion, outDiffuse, outSpecular, reservoir; uint prevReservoir, prevDepth, prevNormal, spatialReuse, lightTiles, rays, halfD, halfS; uint moments, list, args, pad; };
// rays: 0 = a path for every pixel, 1 = for every other one, like a chess board that swaps its colours every frame, 2 = the same where the picture is new or shiny, and for one of four where the average of the last frames is already good
ConstantBuffer<Push> g : register(b0);

struct Reservoir { uint light, prim; float2 u; float W, M; }; // prim < 2^24
Reservoir unpackReservoir(uint4 v) { Reservoir r; r.light = v.x; r.u = float2(v.y & 0xFFFF, v.y >> 16) / 65535.0; r.W = asfloat(v.z); r.M = float(v.w >> 24) / 4; r.prim = v.w & 0xFFFFFF; return r; }
uint4 packReservoir(Reservoir r) { uint2 q = uint2(round(saturate(r.u) * 65535)); return uint4(r.light, q.x | (q.y << 16), asuint(r.W), (min(uint(r.M * 4), 255u) << 24) | r.prim); }
float targetFunction(Surface s, float3 v, Light L, uint prim, float2 u, out LightSample ls, out BrdfEval b) {
    ls = sampleLight(L, prim, s.position, u); b = evalBrdf(s, v, ls.dir, L.type == LIGHT_MESH); return luminance((b.diffuse * s.diffuseAlbedo() + b.specular) * ls.irradiance);
}
// ReSTIR: a few candidates are drawn, one survives and is tested for visibility, then it competes with what this pixel and a neighbour found in the
// last frames. The test comes before the reuse: a bright light that is hidden here would otherwise push out all the others.
struct Survivor { Reservoir r; float wSum, target; LightSample ls; BrdfEval b; };
bool lightsAreFew() { return g_frame.lightCount <= 4 && g_frame.meshLightCount == 0; } // look at all of them and do without the reuse
Survivor candidates(uint2 px, Surface s, float3 v, inout Rng rng) {
    Survivor o; o.r.light = NO_INDEX; o.r.prim = 0; o.r.u = 0; o.r.W = 0; o.r.M = 1; o.wSum = o.target = 0; o.ls.irradiance = 0; o.ls.dir = s.normal; o.ls.dist = 0; o.b.diffuse = o.b.specular = 0; LightSample ls; BrdfEval b;
    const bool few = lightsAreFew(); const uint M = few ? g_frame.lightCount : 4;
    for (uint i = 0; i < M; i++) {
        LightPick k; if (few) { k.light = i; k.prim = 0; k.invPdf = M; k.L = loadLight(i); } else k = pickTileLight(g.lightTiles, px, rng); if (!lightMatters(k.L, s.position, s.normal, v, max3(s.f0()), sq(s.roughness))) continue;
        float2 u = rng.next2(); float p = targetFunction(s, v, k.L, k.prim, u, ls, b), w = p * k.invPdf / M; o.wSum += w; if (w > 0 && rng.white() * o.wSum < w) { o.r.light = k.light; o.r.prim = k.prim; o.r.u = u; o.target = p; o.ls = ls; o.b = b; }
    }
    o.r.W = o.target > 0 ? o.wSum / o.target : 0; return o;
}
bool reuse(uint2 px, Surface s, float3 v, float viewDepth, inout Rng rng, inout Survivor o) { // true when an older light won
    bool older = false; float wTotal = o.wSum; if (!g_frame.historyValid) return false; LightSample ls; BrdfEval b; // every reservoir counts with weight p * W * M
    Texture2D<float2> motion = ResourceDescriptorHeap[g.motion]; Texture2D<uint4> prev = ResourceDescriptorHeap[g.prevReservoir]; Texture2D<float> pd = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float4> pn = ResourceDescriptorHeap[g.prevNormal]; float2 base = float2(px) + 0.5 + motion[px];
    for (uint k = 0; k < 1 + g.spatialReuse && o.r.M < 4; k++) { // the neighbour only helps out where there is no history: what is in shadow there may be lit here, and the average would get too dark
        float2 q = base + (k == 0 ? float2(rng.white(), rng.white()) - 0.5 : diskSample(float2(rng.white(), rng.white())) * 24); int2 qi = int2(floor(q)); if (any(qi < 0) || qi.x >= int(g_frame.renderW) || qi.y >= int(g_frame.renderH)) continue;
        float d = pd[qi]; if (abs(d - viewDepth) > 0.1 * viewDepth || dot(octDecode(pn[qi].xy), s.normal) < 0.9) continue;
        Reservoir h = unpackReservoir(prev[qi]); if (h.M <= 0) continue; h.M = min(h.M, k == 0 ? 6 : 4); o.r.M += h.M; if (h.light >= g_frame.lightCount) continue;
        float p = targetFunction(s, v, loadLight(h.light), h.prim, h.u, ls, b), w = p * h.W * h.M; wTotal += w; if (w > 0 && rng.white() * wTotal < w) { o.r.light = h.light; o.r.prim = h.prim; o.r.u = h.u; o.target = p; o.ls = ls; o.b = b; older = true; }
    }
    o.r.W = o.target > 0 ? wTotal / (o.target * o.r.M) : 0; return older;
}

// The surface behind a pixel, from the G-buffer
Surface loadSurface(uint2 px, float depth) {
    Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; float4 a = aT[px], n = nT[px], m = mT[px];
    Surface s; s.position = worldFromDepth(px, depth); s.normal = octDecode(n.xy); s.geoNormal = octDecode(n.zw); s.baseColor = a.rgb * a.rgb; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; unpackIor(m.w, m.y, s.ior, s.translucency); s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true; return s;
}

// Sun and local lights. A pass of its own: two medium shaders run faster than a big one, and a big one hung the GPU.
[numthreads(8, 8, 1)] void direct(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return;
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outDiffuse], oS = ResourceDescriptorHeap[g.outSpecular]; float depth = depthT[px];
    if (depth <= 0) { oD[px] = 0; oS[px] = 0; if (g_frame.lightCount) { RWTexture2D<uint4> r = ResourceDescriptorHeap[g.reservoir]; r[px] = uint4(NO_INDEX, 0, 0, 0); } return; }
    Surface s = loadSurface(px, depth); float3 v = normalize(g_frame.cameraPos.xyz - s.position), o = offsetRay(s.position, s.geoNormal), diffuse = 0, specular = 0; Rng rng = makeRng(px, g_frame.frameIndex, 0); rng.state = pcg(rng.state);
    Survivor o1; const bool few = lightsAreFew(); const uint steps = g_frame.lightCount == 0 ? 1 : few ? 2 : 3;
    for (uint k = 0; k < steps; k++) { // 0 = sun, 1 = the best new candidate, 2 = the light that is used
        float3 l = s.normal, d = 0, sp = 0; float dist = FLT_BIG; bool known = false;
        if (k == 0) { if (sunEnabled()) { l = sunDirectionSample(rng.next2()); BrdfEval b = evalBrdf(s, v, l); d = b.diffuse * g_frame.sunColor.rgb; sp = b.specular * g_frame.sunColor.rgb; } }
        else { if (k == 1) o1 = candidates(px, s, v, rng); else known = !reuse(px, s, v, depth, rng, o1); l = o1.ls.dir; dist = o1.ls.dist * 0.999; d = o1.b.diffuse * o1.ls.irradiance * o1.r.W; sp = o1.b.specular * o1.ls.irradiance * o1.r.W; }
        if (max3(d + sp) <= 0) continue;
        if (!known && traceShadow(s.translucency > 0 && dot(l, s.geoNormal) < 0 ? offsetRay(s.position, -s.geoNormal) : o, l, dist, rng.white())) { if (k > 0) o1.r.W = o1.wSum = o1.target = 0; continue; }
        if (k == 1 && !few) continue; diffuse += d; specular += sp;
    }
    if (g_frame.lightCount > 0) { RWTexture2D<uint4> outR = ResourceDescriptorHeap[g.reservoir]; outR[px] = packReservoir(o1.r); }

    oD[px] = float4(toHalf(diffuse), 0); oS[px] = float4(toHalf(clampFirefly(specular, 500)), 0); // not divided by the specular albedo yet
}

// Which pixels get a path of their own in this frame. They are written to a list, eight by eight, so that the GPU does not spend time on the others
groupshared uint gs_count, gs_first;
[numthreads(8, 8, 1)] void choose(uint2 px : SV_DispatchThreadID, uint gi : SV_GroupIndex) {
    if (gi == 0) { gs_count = 0; gs_first = 0; } GroupMemoryBarrierWithGroupSync(); RWTexture2D<float4> tD = ResourceDescriptorHeap[g.halfD]; bool own = false; uint slot = 0;
    if (px.x < uint(g_frame.renderW) && px.y < uint(g_frame.renderH)) {
        Texture2D<float> depthT = ResourceDescriptorHeap[g.depth], pd = ResourceDescriptorHeap[g.prevDepth]; const float depth = depthT[px]; if (depth > 0) {
            Texture2D<float4> mT = ResourceDescriptorHeap[g.material], hM = ResourceDescriptorHeap[g.moments]; Texture2D<float2> motion = ResourceDescriptorHeap[g.motion]; const float4 m = mT[px]; const int2 q = int2(floor(float2(px) + 0.5 + motion[px])); bool settled = false;
            if (g_frame.historyValid && m.x > 0.4 && m.y <= 0 && m.z <= 0 && all(q >= 0) && q.x < int(g_frame.renderW) && q.y < int(g_frame.renderH)) settled = abs(pd[q] - depth) < 0.1 * depth && min(hM[q].z, hM[q].w * 2) >= 16;
            static const uint turn[4] = {0, 3, 1, 2}; own = settled ? ((px.x & 1) | (px.y & 1) << 1) == turn[g_frame.frameIndex & 3] : ((px.x + px.y + g_frame.frameIndex) & 1) == 0; }
        if (!own) tD[px] = float4(0, 0, 0, -1);
    }
    if (own) InterlockedAdd(gs_count, 1, slot); GroupMemoryBarrierWithGroupSync(); RWByteAddressBuffer a = ResourceDescriptorHeap[g.args];
    if (gi == 0 && gs_count) { uint first, old; a.InterlockedAdd(12, gs_count, first); gs_first = first; a.InterlockedMax(0, (first + gs_count + 63) / 64, old); a.InterlockedMax(4, 1, old); a.InterlockedMax(8, 1, old); } GroupMemoryBarrierWithGroupSync();
    if (own) { RWStructuredBuffer<uint> list = ResourceDescriptorHeap[g.list]; list[gs_first + slot] = px.x | px.y << 16; }
}
// Light from everywhere else: one path per pixel, or two for glass (choosing between reflection and refraction at random is the main source of noise there)
[numthreads(8, 8, 1)] void indirect(uint2 id : SV_DispatchThreadID, uint gi : SV_GroupIndex, uint3 gid : SV_GroupID) {
    uint2 chosen = 0; if (g.rays == 2) { ByteAddressBuffer a = ResourceDescriptorHeap[g.args]; StructuredBuffer<uint> list = ResourceDescriptorHeap[g.list]; const uint k = gid.x * 64 + gi; if (k >= a.Load(12)) return; const uint v = list[k]; chosen = uint2(v & 0xFFFF, v >> 16); }
    const uint2 px = g.rays == 2 ? chosen : g.rays ? uint2(id.x * 2 + ((id.y + g_frame.frameIndex) & 1), id.y) : id;
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return;
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; float depth = depthT[px]; if (depth <= 0) return;
    RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outDiffuse], oS = ResourceDescriptorHeap[g.outSpecular]; Surface s = loadSurface(px, depth); float3 v = normalize(g_frame.cameraPos.xyz - s.position), o = offsetRay(s.position, s.geoNormal);
    float nv = max(dot(s.normal, v), 1e-3), hitD = 0, hitS = 0; float3 diffuse = g.rays ? 0 : oD[px].rgb, specular = g.rays ? 0 : oS[px].rgb; Rng rng = makeRng(px, g_frame.frameIndex, 2), w = makeRngWhite(px, g_frame.frameIndex, 1); rng.state = pcg(rng.state);
    const uint wide = g.rays == 2 ? 2 : 1, dice = pcg(px.x / (8 * wide) + pcg(px.y / (4 * wide) + pcg(g_frame.frameIndex))) & 15; // 8x4 pixels refresh the cache together: GPUs run 32 pixels in lockstep, one long path makes all of them wait
    float3 specA = max(specularAlbedo(s.f0(), nv, s.roughness), 0.02), refracted = 0; uint paths = 1; bool isDiffuse = false; float limit = 50, F = 1, kD = 0;
    Path p; p.origin = o; p.dir = mirrored(-v, s.normal, s.geoNormal); p.T = 1; p.cone = depth * g_frame.pixelSpread; p.spread = g_frame.pixelSpread; p.stage = STAGE_FOLLOW; p.inside = false; p.smooth = true;
    if (s.transmission > 0 && rng.next() < s.transmission) { F = fresnelDielectric(nv, 1 / s.ior); refracted = refract(-v, s.normal, 1 / s.ior); p.T = F; if (F < 0.12) p.spread = max(p.spread, BLURRED * 1.01); /* a tenth of the picture: colours from the cache will do */ paths = F < 1 && dot(refracted, refracted) > 0.5 ? 2 : 1; }
    else {
        float pc = 0.3 * s.clearcoat, Fc = fresnel(0.04, nv).x * s.clearcoat, kb = (1 - Fc) / (1 - pc), ps = specularProbability(s, nv), xi = rng.next(); float2 u = rng.next2();
        if (xi < pc) p.T = Fc / pc;
        else if ((xi - pc) / (1 - pc) < ps) { float3 l, wt; float pdf; if (sampleSpecular(s, v, u, l, wt, pdf)) { p.dir = l; p.T = wt * kb / ps; p.spread += s.roughness * s.roughness * 0.5; p.smooth = s.roughness < LIGHT_RAY_ROUGHNESS; limit = lerp(50, 12, s.roughness); } else paths = 0; }
        else { p.dir = toWorld(cosineSample(u), s.normal); p.spread = 0.1; p.stage = STAGE_SHADE; p.smooth = false; isDiffuse = true; limit = 30; kD = saturate(1 - luminance(specA)) * kb / (1 - ps); if (dot(p.dir, s.geoNormal) <= 0) paths = 0; }
    }
    for (uint n1 = 0; n1 < paths; n1++) {
        if (n1 == 1) { p.origin = offsetRay(s.position, -s.geoNormal); p.dir = normalize(refracted); p.T = (1 - F) * s.baseColor; p.inside = true; }
        float hit; const float3 L = clampFirefly(tracePath(p, dice, w, hit), limit); if (isDiffuse) { diffuse += L * kD; hitD = hit; } else { specular += L; hitS = hit; }
    }
    diffuse = toHalf(diffuse); specular = toHalf(specular / lerp(specA, 1, s.transmission));
    if (g.rays) { RWTexture2D<float4> tD = ResourceDescriptorHeap[g.halfD], tS = ResourceDescriptorHeap[g.halfS]; tD[px] = float4(diffuse, hitD); tS[px] = float4(specular, hitS); } else { oD[px] = float4(diffuse, hitD); oS[px] = float4(specular, hitS); }
}
// With half of the rays: pixels without a path of their own take the light of the four around them, as far as those lie on the same surface
[numthreads(8, 8, 1)] void share(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (px.x >= uint(size.x) || px.y >= uint(size.y)) return;
    Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; const float depth = depthT[px]; if (depth <= 0) return;
    RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outDiffuse], oS = ResourceDescriptorHeap[g.outSpecular], tD = ResourceDescriptorHeap[g.halfD], tS = ResourceDescriptorHeap[g.halfS];
    const Surface s = loadSurface(px, depth); const float3 v = normalize(g_frame.cameraPos.xyz - s.position), specA = max(specularAlbedo(s.f0(), max(dot(s.normal, v), 1e-3), s.roughness), 0.02); float4 d = 0, sp = 0;
    if (g.rays == 2 ? tD[px].w >= 0 : ((px.x + px.y + g_frame.frameIndex) & 1) == 0) { d = tD[px]; sp = tS[px]; }
    else {
        float sumD = 0, sumS = 0; static const int2 around[8] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1), int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1)}; const float thick = 0.02 + depth * g_frame.pixelSpread * 3, sharp = lerp(256, 8, saturate(s.roughness * 2));
        for (uint i = 0; i < (g.rays == 2 ? 8 : 4); i++) {
            const int2 q = int2(px) + around[i]; if (any(q < 0) || any(q >= size)) continue; const float4 qD = tD[q]; if (qD.w < 0) continue; const float z = depthT[q]; if (z <= 0) continue;
            const Surface o = loadSurface(q, z); const float c = saturate(dot(o.normal, s.normal)), w = exp(-abs(dot(o.position - s.position, s.geoNormal)) / thick) + 1e-3, wd = w * (pow(c, 8) + 1e-3), ws = w * (pow(c, sharp) + 1e-3) * exp(-abs(o.roughness - s.roughness) * 12); d += qD * wd; sumD += wd; sp += tS[q] * ws; sumS += ws;
        }
        d /= max(sumD, 1e-9); sp /= max(sumS, 1e-9);
    }
    oD[px] = float4(toHalf(oD[px].rgb + d.rgb), d.w); oS[px] = float4(toHalf(oS[px].rgb / lerp(specA, 1, s.transmission) + sp.rgb), sp.w);
}
