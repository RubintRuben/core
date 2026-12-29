// A path that walks through mirrors and glass to the first rough surface and takes its light from the radiance cache.
#ifndef CORE_PATH_HLSL
#define CORE_PATH_HLSL
#include "include/light.hlsl"
#include "include/cache.hlsl"
// Emission found by a ray. Emissive meshes in the light list were already sampled directly unless the ray left a smooth surface.
float3 hitEmission(Surface h, bool smooth) { return smooth || !(h.flags & SURF_LIGHT) ? h.emissive : 0; }
#define STAGE_FOLLOW 0 // walk through mirrors and glass until a rough surface or the sky is reached
#define STAGE_SHADE 1  // the next hit is shaded
#define BLURRED 0.03   // spread of a ray, in radians, from which on a cell of the cache is as good as the surface
#define STAGE_LAST 2   // bounce of the shaded hit, ends in the radiance cache
float3 cacheNormal(Surface s) { return (s.flags & SURF_LOOSE) ? 0 : s.geoNormal; }
// A steep ripple can mirror a flat view ray into the surface it came from, where it would only hit the same water again: it leaves upwards instead
float3 mirrored(float3 d, float3 n, float3 gn) { const float3 r = reflect(d, n); const float k = dot(r, gn); return k < 0.02 ? normalize(r + gn * (0.02 - 2 * min(k, 0))) : r; }
float3 clampFirefly(float3 v, float limit) { float l = luminance(v) * g_frame.exposure; return l > limit ? v * (limit / l) : v; }
static float3 g_firstNormal; // of the first surface that the last path has hit, 0 = none or loose leaves
static bool g_firstSun; // did a ray find the sun there?
bool sunMatters(float3 n) { return luminance(sunOn(n)) * g_frame.exposure > 3; } // to eyes that are used to a room a spot of sun is so bright that its edges have to be exact
struct Path { float3 origin, dir; float3 T; float cone, spread; uint stage; bool inside, smooth; };
// Radiance arriving along the path, times its throughput
float3 tracePath(Path p, uint refreshDice, inout Rng rng, out float hitT, float clear = 0) {
    const bool useCache = !(g_frame.flags & FRAME_FLAG_NO_CACHE); float3 L = 0, e = 0, shadeT = 0, shadeP = 0, shadeN = 0, shadeA = 0, shadeE = 0, cached = 0, sunE = 0; bool shaded = false, fromCache = false, plain = false, insert = false, inSun = false; hitT = 0; g_firstSun = false;
    for (uint i = 0; i < 8; i++) {
        Hit h = traceClosest(p.origin, p.dir, FLT_BIG, rng.white(), p.stage == STAGE_FOLLOW && p.smooth ? RAYMASK_VISIBLE : RAYMASK_SCATTER, i == 0 ? clear : 0) /* blurred light goes straight through clear water */; if (i == 0) hitT = h.valid ? h.t : 1000;
        if (!h.valid) { float3 sky = skyRadiance(p.dir, p.stage == STAGE_LAST ? 4 : p.stage == STAGE_SHADE || p.spread > 0.1 ? 3 : 0); if (p.stage == STAGE_LAST) e += sky; else L += p.T * sky; break; }
        p.cone += h.t * p.spread;
        if (useCache && (p.stage != STAGE_FOLLOW || p.spread > BLURRED)) { // what is seen this blurred can take its colour from the cache as well: material shaders are the most expensive part of a hit
            const float3 at = p.origin + p.dir * h.t; float3 n, a, glow, through; uint flags, cell; hitPlace(h.instance, h.geometry, h.prim, p.dir, n, flags, through); const bool last = p.stage == STAGE_LAST; if (i == 0) g_firstNormal = n;
            if (max3(through) > 0 && p.stage != STAGE_FOLLOW) { if (!last) p.T *= through; p.origin = offsetRay(at, -n); continue; } // scattered light goes straight on through water and panes
            if (!(flags & (MAT_TRANSMISSIVE | MAT_UNLIT)) && (last || h.t > cacheCellSize(at) * (float(refreshDice) + 0.5) / 16)) { float lit; float4 c = cacheCell(at, n, rng, cell, lit); if (!(lit > 0 && sunMatters(n))) { c.rgb += lit * sunOn(n); if (c.w >= 8 && (last || refreshDice >= (c.w < 48 ? 4 : 1)) && cacheColor(cell, a, glow)) { if (last) e += a * c.rgb + glow; else L += p.T * (a * c.rgb + glow); break; } } }
        }
        Surface s = surfaceFromHit(h.instance, h.geometry, h.prim, h.bary, p.dir, p.cone); float nv = max(-dot(s.normal, p.dir), 1e-3); if (i == 0) g_firstNormal = cacheNormal(s); bool look = false; // is it worth a ray whether the sun shines here?
        if (p.stage == STAGE_LAST) { e += hitEmission(s, false); if (useCache) { uint cell; float lit; float4 c = cacheCell(s.position, cacheNormal(s), rng, cell, lit); look = lit > 0 && sunMatters(s.geoNormal); if (!look) c.rgb += lit * sunOn(s.geoNormal); e += (s.diffuseAlbedo() + specularAlbedo(s.f0(), 0.5, s.roughness)) * c.rgb; } }
        const bool last = p.stage == STAGE_LAST; if (last) p.smooth = false; if (!last && p.inside) p.T *= exp(-s.attenuation * h.t);
        if (!last) L += p.T * ((s.flags & MAT_UNLIT) ? s.baseColor + s.emissive : hitEmission(s, p.smooth || (i == 0 && (g_frame.flags & FRAME_FLAG_FAST) && !(s.flags & SURF_BULB)))); if (s.flags & MAT_UNLIT) break;
        float3 albedo = s.diffuseAlbedo() * (1 - luminance(specularAlbedo(s.f0(), nv, s.roughness))) + specularAlbedo(s.f0(), 0.5, s.roughness), nextDir = 0, nextT = 0; bool follow = false;
        if (p.stage == STAGE_FOLLOW) {
            if (s.transmission > 0 && rng.white() < s.transmission) {
                float eta = s.frontFace ? 1 / s.ior : s.ior, F = fresnelDielectric(nv, eta); float3 r = refract(p.dir, s.normal, eta); const bool mirror = rng.white() < F || dot(r, r) < 0.5;
                p.dir = mirror ? mirrored(p.dir, s.normal, s.geoNormal) : normalize(r); p.origin = offsetRay(s.position, mirror ? s.geoNormal : -s.geoNormal); if (!mirror) { p.T *= s.baseColor; p.inside = s.frontFace; } continue;
            }
            if (s.roughness < 0.25 && i < 5 && p.spread < 0.015) { // mirrors in blurry reflections are not worth a longer path
                float ps = specularProbability(s, nv);
                if (rng.white() < ps) { float3 l, w; float pdf; if (!sampleSpecular(s, -p.dir, rng.next2(), l, w, pdf)) break; follow = true; nextDir = l; nextT = w / ps; }
                else albedo = s.diffuseAlbedo() * (1 - luminance(specularAlbedo(s.f0(), nv, s.roughness))) / max(1 - ps, 0.05);
            }
        }
        // Sunlight that glances off this surface into the path. The cache only knows diffuse light, and polished floors throw a lot of sun at the walls.
        Surface q = s; if (!p.smooth) q.roughness = max(s.roughness, LIGHT_RAY_ROUGHNESS); float3 glint = sunEnabled() ? (last ? 1 : p.T) * evalBrdf(q, -p.dir, g_frame.sunDirection.xyz).specular * g_frame.sunColor.rgb : 0; const bool glints = luminance(glint) * g_frame.exposure > 0.01;
        const bool shade = !follow && !last; float4 c = 0; if (shade && useCache && h.t > cacheCellSize(s.position) * (float(refreshDice) + 0.5) / 16) { uint cell; float lit; c = cacheCell(s.position, cacheNormal(s), rng, cell, lit); look = lit > 0 && sunMatters(s.geoNormal); if (!look) c.rgb += lit * sunOn(s.geoNormal); } if (shade) { shaded = true; shadeT = p.T * albedo; shadeA = s.diffuseAlbedo() + specularAlbedo(s.f0(), 0.5, s.roughness) * (1 - 0.5 * s.transmission); shadeE = hitEmission(s, false); plain = s.roughness > 0.4 && s.metallic < 0.5 && !(s.flags & SURF_LIGHT); cached = c.rgb; fromCache = c.w >= 8; } const bool refresh = shade && !(fromCache && refreshDice >= (c.w < 48 ? 4 : 1));
        if (refresh || glints || look) { float3 sun; const float3 d = directIrradiance(s.position, s.normal, s.geoNormal, rng, !refresh, sun); if (last) { if (look) e += (s.diffuseAlbedo() + specularAlbedo(s.f0(), 0.5, s.roughness)) * sun; } else { e = d; sunE = sun; inSun = any(sun > 0); if (look) cached += sun; if (i == 0 && (look || !fromCache)) g_firstSun = inSun && sunMatters(s.geoNormal); } if (glints && any(sun > 0)) { if (p.stage != STAGE_FOLLOW) glint = clampFirefly(glint, 200); if (last) e += glint; else L += glint; } }
        if (last) break;
        if (follow) { p.T *= nextT; p.origin = offsetRay(s.position, s.geoNormal); p.dir = nextDir; p.smooth = true; continue; }
        if (!refresh) break;
        insert = true; shadeP = s.position; shadeN = cacheNormal(s); p.dir = toWorld(cosineSample(float2(rng.white(), rng.white())), s.normal); if (dot(p.dir, s.geoNormal) <= 0) break;
        p.origin = offsetRay(s.position, s.geoNormal); p.stage = STAGE_LAST; p.cone = 0; p.spread = 0.1;
    }
    if (shaded) { const bool loose = all(shadeN == 0); if (useCache && insert) cacheInsert(shadeP, shadeN, loose ? e + sunE : e, inSun && !loose, shadeA, shadeE, plain, rng.white()); L += shadeT * (fromCache ? cached : e + sunE); }
    return L;
}
#endif
