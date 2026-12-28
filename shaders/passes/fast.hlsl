// Lighting without rays: shadow maps, ambient occlusion, light of the sky and reflections from the picture. Output like passes/lighting.hlsl.
#include "include/fast.hlsl"
#include "include/light.hlsl"
#ifdef RAYS
#include "include/cache.hlsl"
#endif
struct Push { uint albedo, normal, material, depth, outA, outB, occlusion, lightTiles; uint previous, prevDepth, vis, visible, behind, behindDepth, emissive, gatherD, gatherS; };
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
    if (g_frame.lightCount == 0) return; Rng rng = makeRng(px, g_frame.frameIndex, 11); const bool all = g_frame.lightCount <= 12 && g_frame.meshLightCount == 0;
#ifdef RAYS
    const uint n = all ? g_frame.lightCount : 5;
#else
    const uint n = all ? g_frame.lightCount : LIGHT_TILE_SLOTS; StructuredBuffer<uint4> tiles = ResourceDescriptorHeap[g.lightTiles]; const uint tile = (px.y / 16 * lightTilesX() + px.x / 16) * LIGHT_TILE_SLOTS;
#endif
    for (uint i = 0; i < n; i++) {
        LightPick k; if (all) { k.light = i; k.prim = 0; k.invPdf = 1; k.L = loadLight(i); } 
#ifdef RAYS
        else { k = pickTileLight(g.lightTiles, px, rng); k.invPdf /= n; }
#else
        else { k.light = tiles[tile + i].x; if (k.light == NO_INDEX) break; k.prim = 0; k.invPdf = 1; k.L = loadLight(k.light); }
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
        const float lit = max3(b.diffuse + b.specular) > 0 ? lampShadow(k.light, s.position, dot(ls.dir, s.geoNormal) < 0 ? -s.geoNormal : s.geoNormal, turn) : 0;
#endif
        diffuse += b.diffuse * lit * e; specular += b.specular * e * lit;
    }
}
bool lastUv(Texture2D<float> dT, float2 uv, out float2 last) { const float4 q = mul(g_frame.prevWorldToClipNoJitter, float4(g_frame.cameraPos.xyz + primaryRay(uv) * dT[uint2(uv * float2(g_frame.renderW, g_frame.renderH))], 1)); last = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); return q.w > 0 && all(last > 0) && all(last < 1); } // where the picture before showed this place
Surface loadSurface(uint2 px, float depth) {
    Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float4 a = aT[px], n = nT[px], m = mT[px];
    Surface s; s.position = worldFromDepth(px, depth); s.normal = octDecode(n.xy); s.geoNormal = octDecode(n.zw); s.baseColor = a.rgb * a.rgb; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; unpackIor(m.w, m.y, s.ior, s.translucency); s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true; return s;
}
[numthreads(8, 8, 1)] void shade(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outA], oS = ResourceDescriptorHeap[g.outB]; const float depth = dT[px]; if (depth <= 0) { oD[px] = 0; oS[px] = 0; return; }
    const Surface s = loadSurface(px, depth); const float3 v = normalize(g_frame.cameraPos.xyz - s.position); const float nv = max(dot(s.normal, v), 1e-3), turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)); float3 diffuse = 0, specular = 0; const float3 specA = max(specularAlbedo(s.f0(), nv, s.roughness), 0.02);
    lamps(px, s, v, turn, diffuse, specular);
    { // reflections: the picture itself, then the sky and what hides it. The probes add the light of the surroundings on matt surfaces (passes/gather.hlsl, compose.hlsl)
        Texture2D<float4> gD = ResourceDescriptorHeap[g.gatherD], gS = ResourceDescriptorHeap[g.gatherS]; const float3 solid = gD[px].rgb / g_frame.exposure * 0.45; float3 L = gS[px].rgb / g_frame.exposure; const float sharp = 1 - smoothstep(0.25, 0.45, s.roughness); const float3 r = reflect(-v, s.normal);
        if (sharp > 0) { float2 uv; float3 q = farReflection(s.position, s.geoNormal, r, s.roughness, turn, solid); float2 hit; if (g.previous != NO_INDEX && screenRay(dT, s.position + s.geoNormal * 0.01, r, turn, 18, 25, uv) && lastUv(dT, uv, hit)) { Texture2D<float4> t = ResourceDescriptorHeap[g.previous]; const float2 e = min(hit, 1 - hit); q = lerp(q, min(t.SampleLevel(s_clamp, hit, 0).rgb, 300) / max(g_frame.prevExposure, 1e-9), saturate(min(e.x, e.y) * 12)); } L = lerp(L, q, sharp); }
        specular += L * specA; if (s.clearcoat > 0) specular += farReflection(s.position, s.geoNormal, reflect(-v, s.geoNormal), 0.05, turn, solid) * fresnel(0.04, saturate(dot(s.geoNormal, v))).x * s.clearcoat;
    }
    oD[px] = float4(toHalf(diffuse), 0); oS[px] = float4(toHalf(specular / lerp(specA, 1, s.transmission)), 1);
}

// Water and glass, over the finished picture of what lies behind
[numthreads(8, 8, 1)] void glass(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float4> back = ResourceDescriptorHeap[g.behind]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.outA]; Texture2D<uint> visT = ResourceDescriptorHeap[g.vis]; const uint id = visT[px]; if (id == 0) { o[px] = back[px]; return; }
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth], bT = ResourceDescriptorHeap[g.behindDepth]; const float depth = dT[px]; const Surface s = loadSurface(px, depth); const float3 ray = g_frame.cameraPos.xyz - s.position, v = normalize(ray); const float2 size = float2(g_frame.renderW, g_frame.renderH); const float nv = max(dot(s.normal, v), 1e-3), turn = ign(float2(px) + 5.588238 * (g_frame.frameIndex & 63)), E = g_frame.exposure;
    StructuredBuffer<uint2> list = ResourceDescriptorHeap[g.visible]; const uint2 w = list[(id - 1) >> 7]; const Instance inst = loadInstance(w.x); const Mesh m = loadMesh(inst.mesh); ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(m.buffer)]; const Material mat = loadMaterial(materialIndex(inst, loadGeometry(m.geometryOffset + (b.Load<Meshlet>(m.meshletOffset + w.y * 32).counts >> 16)))); const float3 fade = float3(mat.attenuationR, mat.attenuationG, mat.attenuationB);
    const float F = fresnelDielectric(nv, 1 / max(s.ior, 1.01)), open = skyVisibility(s.position, turn); const float3 r = refract(-v, s.normal, 1 / max(s.ior, 1.01)); const float cosv = 1 / length(primaryRay(pixelUv(px)));
    float2 uv = (float2(px) + 0.5) / size; float z = bT[px]; const bool pane = (inst.flags & INST_PANE) && max3(fade) <= 0; const float gap = z > 0 ? (z - depth) / cosv : 50, go = pane ? 0 : min(gap * 0.8, 1.5); /* light leaves a pane in the direction it came from */ const float4 q = mul(g_frame.worldToClipNoJitter, float4(s.position + r * go, 1)); const float2 t = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); if (all(t > 0) && all(t < 1)) { const float z2 = bT[uint2(t * size)]; if (z2 <= 0 || z2 > depth) { uv = t; z = z2; } }
    const float path = z > 0 ? min((z - depth) / cosv, 50) : 50; const float3 through = back.SampleLevel(s_clamp, uv, 0).rgb / E * s.baseColor * exp(-fade * min(path, 12)); const float3 d = reflect(-v, s.normal), up = d.y < 0.02 && s.geoNormal.y > 0.9 ? normalize(float3(d.x, 0.02 - d.y * 0.5, d.z)) : d; float3 L = 0; float2 hit; const bool seen = screenRay(bT, s.position + s.geoNormal * 0.02, up, turn, 20, 45, hit); const float2 rim = min(hit, 1 - hit); const float known = seen ? saturate(min(rim.x, rim.y) * 10) : 0;
#ifdef RAYS
    { Rng rng = makeRng(px, g_frame.frameIndex, 21); const float3 from = offsetRay(s.position, s.geoNormal); const Hit h = traceClosest(from, up, FLT_BIG, turn, RAYMASK_SCATTER); // colour and light of what it hits come from the radiance cache
        if (!h.valid) L = skyRadiance(up); else { float3 n, a, glow, through; uint flags, cell; hitPlace(h.instance, h.geometry, h.prim, up, n, flags, through); const float4 c = cacheLookup(from + up * h.t, n, rng, cell); L = c.w > 0 && cacheColor(cell, a, glow) ? a * c.rgb + glow : ambientLight(n, 0.6) * float3(0.13, 0.15, 0.07); } }
#else
    L = farReflection(s.position, s.geoNormal, up, s.roughness, turn, ambientLight(-up, 0.45) * float3(0.13, 0.15, 0.07));
#endif
    if (known > 0) L = lerp(L, back.SampleLevel(s_clamp, hit, 0).rgb / E, known);
    
#ifdef RAYS
    const float sun = sunEnabled() && dot(s.geoNormal, g_frame.sunDirection.xyz) > 0 && !traceShadow(offsetRay(s.position, s.geoNormal), sunDirectionSample(float2(turn, frac(turn * 7.13))), FLT_BIG, 0.5) ? 1 : 0;
#else
    const float sun = sunEnabled() ? sunShadow(s.position, s.geoNormal, turn) : 0;
#endif
    const BrdfEval k = evalBrdf(s, v, g_frame.sunDirection.xyz); float3 glint = k.specular * g_frame.sunColor.rgb * sun, diffuse = 0, unused = 0; Surface matt = s; matt.transmission = 0; lamps(px, matt, v, turn, diffuse, glint); const float nl = saturate(dot(s.normal, g_frame.sunDirection.xyz)); diffuse += (nl * INV_PI * g_frame.sunColor.rgb * sun + ambientLight(s.normal, open)); glint = min(glint, 400 / E);
    float3 c = lerp(diffuse * s.baseColor, through, s.transmission) * (1 - F) + L * F + glint; if (g.emissive != NO_INDEX) { Texture2D<float3> eT = ResourceDescriptorHeap[g.emissive]; c += eT[px]; } o[px] = float4(min(finite3(applyFog(c, -v, length(ray))) * E, 60000), 1);
}
