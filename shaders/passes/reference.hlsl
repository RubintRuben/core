// Brute force path tracer that accumulates while nothing changes. Ground truth for the real time path and for final quality stills.
#include "include/light.hlsl"
struct Push { uint accum, output, sampleIndex, maxBounces; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return;
    Rng rng = makeRngWhite(px, g.sampleIndex, 5); float2 uv = (float2(px) + float2(rng.white(), rng.white())) * float2(g_frame.invRenderW, g_frame.invRenderH);
    float3 o = g_frame.cameraPos.xyz, d = normalize(primaryRay(uv)), T = 1, L = 0; float cone = 0; bool specularPath = true, smooth = true, inside = false; // smooth: emission of sampled lights still has to be counted
    for (uint b = 0; b <= g.maxBounces; b++) {
        Hit h = traceClosest(o, d, FLT_BIG, rng.white()); if (!h.valid) { L += T * (skyRadiance(d) + (specularPath ? sunDisc(d) : 0)); break; }
        cone += h.t * (g_frame.pixelSpread + (specularPath ? 0 : 0.05)); Surface s = surfaceFromHit(h.instance, h.geometry, h.prim, h.bary, d, cone); if (inside) T *= exp(-s.attenuation * h.t); if (s.flags & MAT_UNLIT) { L += T * (s.baseColor + s.emissive); break; }
        if (smooth || !(s.flags & SURF_LIGHT)) L += T * s.emissive; if (!smooth) s.roughness = max(s.roughness, LIGHT_RAY_ROUGHNESS); /* path regularisation: no fireflies from caustics */ float3 v = -d; float nv = max(dot(s.normal, v), 1e-3);
        if (s.transmission > 0 && rng.white() < s.transmission) {
            float eta = s.frontFace ? 1 / s.ior : s.ior, F = fresnelDielectric(nv, eta); float3 r = refract(d, s.normal, eta);
            if (rng.white() < F || dot(r, r) < 0.5) { d = reflect(d, s.normal); o = offsetRay(s.position, s.geoNormal); } else { d = normalize(r); T *= s.baseColor; o = offsetRay(s.position, -s.geoNormal); inside = s.frontFace; } continue;
        }
        if (s.translucency < 0) s.translucency = (s.flags & SURF_LOOSE) ? 0.6 : 0; const float3 op = offsetRay(s.position, s.geoNormal), back = offsetRay(s.position, -s.geoNormal); bool through = false; // cloth and leaves: what shines on the other side comes through
        if (sunEnabled()) { float3 l = sunDirectionSample(float2(rng.white(), rng.white())); BrdfEval e = evalBrdf(s, v, l); float3 f = e.diffuse * s.diffuseAlbedo() + e.specular; if (max3(f) > 0 && !traceShadow(dot(l, s.geoNormal) < 0 ? back : op, l, FLT_BIG, rng.white(), RAYMASK_SHADOW | RAYMASK_FINE)) L += T * f * g_frame.sunColor.rgb; }
        if (g_frame.lightCount > 0) { LightPick k = pickLight(rng); k.L.shape = 0; pickTriangle(k, rng); LightSample ls = sampleLight(k.L, k.prim, s.position, float2(rng.white(), rng.white())); BrdfEval e = evalBrdf(s, v, ls.dir, k.L.type == LIGHT_MESH); float3 f = (e.diffuse * s.diffuseAlbedo() + e.specular) * ls.irradiance * k.invPdf; if (max3(f) > 0 && !traceShadow(dot(ls.dir, s.geoNormal) < 0 ? back : op, ls.dir, ls.dist * 0.999, rng.white(), RAYMASK_SHADOW | RAYMASK_FINE)) L += T * f; }
        float ps = specularProbability(s, nv), pc = 0.3 * s.clearcoat, Fc = fresnel(0.04, nv).x * s.clearcoat;
        if (rng.white() < pc) { T *= Fc / pc; d = reflect(d, s.normal); specularPath = false; smooth = true; }
        else { T *= (1 - Fc) / (1 - pc);
            if (rng.white() < ps) { float3 l, w; float pdf; if (!sampleSpecular(s, v, float2(rng.white(), rng.white()), l, w, pdf)) break; T *= w / ps; d = l; specularPath = false; smooth = s.roughness < LIGHT_RAY_ROUGHNESS; }
            else { d = toWorld(cosineSample(float2(rng.white(), rng.white())), s.normal); if (dot(d, s.geoNormal) <= 0) break; T *= s.diffuseAlbedo() * (1 - luminance(specularAlbedo(s.f0(), nv, s.roughness))) / (1 - ps); specularPath = false; smooth = false; const float pb = s.translucency / (1 + s.translucency); if (pb > 0) { through = rng.white() < pb; T *= through ? s.translucency * float3(1.25, 1.15, 0.4) / pb : 1 / (1 - pb); if (through) d = reflect(d, s.geoNormal); } } }
        o = through ? back : op; if (b > 2) { float q = clamp(max3(T), 0.05, 0.95); if (rng.white() > q) break; T /= q; }
    }
    RWTexture2D<float4> acc = ResourceDescriptorHeap[g.accum]; RWTexture2D<float4> out4 = ResourceDescriptorHeap[g.output]; float4 a = g.sampleIndex == 0 ? 0 : acc[px]; a += float4(finite3(L), 1); acc[px] = a; out4[px] = float4(a.rgb / a.w * g_frame.exposure, 1);
}
