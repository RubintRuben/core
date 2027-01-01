// Ray traced reflections and, with rays = Full or Half, bounced light: paths that end in the radiance cache. The sun and the lamps have passes of their own, see sun.hlsl and lamps.hlsl.
// Every kind of ray is traced from exactly one place in the code. Calling the tracing functions from several places inlines a copy for each
// call; that made a shader seven times the size of the reference path tracer, and it hung the GPU (see include/rt.hlsl).
// Output is demodulated: diffuse excludes the albedo, specular excludes the specular albedo. w = hit distance.
#include "include/light.hlsl"
#include "include/path.hlsl"
struct Push { uint albedo, normal, material, depth, motion, outDiffuse, outSpecular, rays; uint halfD, halfS, list, args; };
// rays: 0 = a path for every pixel, 1 = for every other one, like a chess board that swaps its colours every frame, 2 = the same where the picture is new or shiny, and for one of four where the average of the last frames is already good
ConstantBuffer<Push> g : register(b0);

// The surface behind a pixel, from the G-buffer
Surface loadSurface(uint2 px, float depth) {
    Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; float4 a = aT[px], n = nT[px], m = mT[px];
    Surface s; s.position = worldFromDepth(px, depth); s.normal = octDecode(n.xy); s.geoNormal = octDecode(n.zw); s.baseColor = a.rgb * a.rgb; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; unpackIor(m.w, m.y, s.ior, s.translucency); s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true; return s;
}

// Which pixels get a path of their own in this frame. They are written to a list, eight by eight, so that the GPU does not spend time on the others
groupshared uint gs_count, gs_first;
[numthreads(8, 8, 1)] void choose(uint2 px : SV_DispatchThreadID, uint gi : SV_GroupIndex) {
    if (gi == 0) { gs_count = 0; gs_first = 0; } GroupMemoryBarrierWithGroupSync(); bool own = false; uint slot = 0;
    if (px.x < uint(g_frame.renderW) && px.y < uint(g_frame.renderH)) {
        Texture2D<float> depthT = ResourceDescriptorHeap[g.depth]; const float depth = depthT[px]; if (depth > 0) {
            Texture2D<float4> mT = ResourceDescriptorHeap[g.material]; const float4 m = mT[px]; own = (m.x < OWN_MIRROR && ownMirror(px, m.x) > 0) || m.y > 0 || m.z > 0; }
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
    float nv = max(dot(s.normal, v), 1e-3), hitD = 0, hitS = 0; float3 diffuse = g.rays ? 0 : oD[px].rgb, specular = g.rays ? 0 : oS[px].rgb; const bool shiny = g.rays == 2; /* only what mirrors: the probes do the rest */ Rng rng = makeRng(px, g_frame.frameIndex, 2), w = makeRngWhite(px, g_frame.frameIndex, 1); rng.state = pcg(rng.state);
    const uint wide = g.rays == 2 ? 2 : 1, dice = pcg(px.x / (8 * wide) + pcg(px.y / (4 * wide) + pcg(g_frame.frameIndex))) & 15; // 8x4 pixels refresh the cache together: GPUs run 32 pixels in lockstep, one long path makes all of them wait
    float3 specA = max(specularAlbedo(s.f0(), nv, s.roughness), 0.02), refracted = 0; uint paths = 1; bool isDiffuse = false; float limit = 50, F = 1, kD = 0;
    Path p; p.origin = o; p.dir = mirrored(-v, s.normal, s.geoNormal); p.T = 1; p.cone = depth * g_frame.pixelSpread; p.spread = g_frame.pixelSpread; p.stage = STAGE_FOLLOW; p.inside = false; p.smooth = true;
    if (s.transmission > 0 && rng.next() < s.transmission) { F = fresnelDielectric(nv, 1 / s.ior); refracted = refract(-v, s.normal, 1 / s.ior); p.T = F; if (F < 0.12) p.spread = max(p.spread, BLURRED * 1.01); /* a tenth of the picture: colours from the cache will do */ paths = F < 1 && dot(refracted, refracted) > 0.5 ? 2 : 1; }
    else {
        const float own = shiny ? ownMirror(px, s.roughness) : 1; float pc = shiny && own <= 0 ? 1 : 0.3 * s.clearcoat, Fc = fresnel(0.04, nv).x * s.clearcoat, kb = own * (1 - Fc) / max(1 - pc, 1e-3), ps = shiny ? 1 : specularProbability(s, nv), xi = rng.next(); float2 u = rng.next2();
        if (xi < pc) p.T = Fc / pc;
        else if (shiny || (xi - pc) / (1 - pc) < ps) { float3 l, wt; float pdf; if (sampleSpecular(s, v, u, l, wt, pdf)) { p.dir = l; p.T = wt * kb / ps; p.spread += s.roughness * s.roughness * 0.5; p.smooth = s.roughness < LIGHT_RAY_ROUGHNESS; limit = lerp(50, 12, s.roughness); } else paths = 0; }
        else { p.dir = toWorld(cosineSample(u), s.normal); p.spread = 0.1; p.stage = STAGE_SHADE; p.smooth = false; isDiffuse = true; limit = 30; kD = saturate(1 - luminance(specA)) * kb / (1 - ps); if (dot(p.dir, s.geoNormal) <= 0) paths = 0; }
    }
    for (uint n1 = 0; n1 < paths; n1++) {
        if (n1 == 1) { p.origin = offsetRay(s.position, -s.geoNormal); p.dir = normalize(refracted); p.T = (1 - F) * s.baseColor; p.inside = true; }
        float hit; const float3 L = clampFirefly(tracePath(p, dice, w, hit), limit); if (isDiffuse) { diffuse += L * kD; hitD = hit; } else { specular += L; hitS = hit; }
    }
    diffuse = toHalf(diffuse); specular = toHalf(specular / lerp(specA, 1, s.transmission));
    if (shiny) { oS[px] = float4(toHalf(oS[px].rgb + specular), hitS); return; }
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
