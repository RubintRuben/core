// GGX + Lambert with multi-scattering energy compensation, clear coat and rough dielectric transmission.
#ifndef CORE_BRDF_HLSL
#define CORE_BRDF_HLSL
#include "include/material.hlsl"

float3 fresnel(float3 f0, float c) { float x = 1 - saturate(c), x2 = x * x; return f0 + (saturate(50 * luminance(f0)) - f0) * (x2 * x2 * x); }
float fresnelDielectric(float cosI, float eta) { // eta = n_incident / n_transmitted
    float s2 = eta * eta * (1 - cosI * cosI); if (s2 >= 1) return 1; float ct = sqrt(1 - s2);
    float a = (eta * cosI - ct) / (eta * cosI + ct), b = (cosI - eta * ct) / (cosI + eta * ct); return 0.5 * (a * a + b * b);
}
float ggxD(float nh, float a2) { float d = (nh * a2 - nh) * nh + 1; return a2 / (PI * d * d); }
float ggxG1(float nx, float a2) { return 2 * nx / (nx + sqrt(a2 + (1 - a2) * nx * nx)); }
float ggxVis(float nv, float nl, float a2) { return 0.5 / max(nl * sqrt(nv * nv * (1 - a2) + a2) + nv * sqrt(nl * nl * (1 - a2) + a2), 1e-7); } // height correlated G / (4 nv nl)
float2 envBrdf(float nv, float rough) { // how much of the light around is mirrored: scale and bias on F0. Fitted to the exact integral of the lobe below, at most 5 % off. The usual short formulas have a quarter of it on matt surfaces at flat angles: walls beside a window stayed dark
    const float3 x = float3(1, nv, nv * nv), y = float3(1, sq(rough), sq(sq(rough)));
    const float scale = dot(y, float3(dot(x, float3(0.055156, 1.2012, 31.708)), dot(x, float3(9.8, -7.8278, -26.273)), dot(x, float3(-7.029, 21.491, -6.0848)))) / dot(y, float3(dot(x, float3(1, 0.64568, 30.591)), dot(x, float3(8.151, 3.9391, -32.222)), dot(x, float3(-6.0654, 20.225, 29.298))));
    const float bias = dot(y, float3(dot(x, float3(0.93869, -2.2294, 1.2985)), dot(x, float3(0.38414, 0.33041, -0.75324)), dot(x, float3(0.058317, -1.1028, 1.0907)))) / dot(y, float3(dot(x, float3(1, 0.2873, 13.761)), dot(x, float3(14.025, -42.745, 27.309)), dot(x, float3(16.319, 200.68, -112.52)))); return saturate(float2(scale, bias));
}
float3 specularAlbedo(float3 f0, float nv, float rough) { float2 ab = envBrdf(nv, rough); return f0 * ab.x + ab.y * saturate(50 * luminance(f0)); }
float3 energyCompensation(float3 f0, float nv, float rough) { float2 ab = envBrdf(nv, rough); return 1 + f0 * (1 / max(ab.x + ab.y, 0.05) - 1); }

float3 sampleVndf(float3 v, float a, float2 u) { // Dupuy & Benyoub 2023, spherical caps
    float3 vs = normalize(float3(a * v.xy, v.z)); float phi = 2 * PI * u.x, z = (1 - u.y) * (1 + vs.z) - vs.z, s = sqrt(saturate(1 - z * z));
    float3 h = float3(s * cos(phi), s * sin(phi), z) + vs; return normalize(float3(a * h.xy, max(h.z, 1e-6)));
}
struct BrdfEval { float3 diffuse, specular; }; // both already multiplied by n.l; diffuse excludes the albedo
#define LIGHT_RAY_ROUGHNESS 0.3 // below this the specular ray finds emissive geometry on its own, above it the light sampling does; never both
// visibleLight: the light is geometry that reflection rays can hit
BrdfEval evalBrdf(Surface s, float3 v, float3 l, bool visibleLight = false) {
    BrdfEval r; r.diffuse = 0; r.specular = 0; float nl = dot(s.normal, l); if (s.translucency > 0 && dot(s.geoNormal, l) < 0) { r.diffuse = INV_PI * -dot(s.geoNormal, l) * s.translucency * float3(1.25, 1.15, 0.4); return r; } /* a leaf with the light behind it: warmer than from the front */ if (nl <= 0 || dot(s.geoNormal, l) <= 0) return r;
    float nv = max(dot(s.normal, v), 1e-4); float3 h = normalize(v + l); float nh = saturate(dot(s.normal, h)), vh = saturate(dot(v, h));
    float a = max(sq(s.roughness), 0.002), a2 = a * a; float3 f0 = s.f0(), F = fresnel(f0, vh);
    if (!visibleLight || s.roughness >= LIGHT_RAY_ROUGHNESS) r.specular = F * (ggxD(nh, a2) * ggxVis(nv, nl, a2) * nl) * energyCompensation(f0, nv, s.roughness);
    r.diffuse = INV_PI * nl * saturate(1 - luminance(specularAlbedo(f0, nv, s.roughness)));
    if (s.clearcoat > 0) {
        float ca = max(sq(s.clearcoatRoughness), 0.002), Fc = fresnel(0.04, vh).x * s.clearcoat;
        r.specular *= 1 - Fc; if (!visibleLight) r.specular += Fc * ggxD(nh, ca * ca) * ggxVis(nv, nl, ca * ca) * nl; r.diffuse *= 1 - Fc;
    }
    return r;
}
// Samples the GGX lobe. weight = brdf * n.l / pdf (without the clear coat).
bool sampleSpecular(Surface s, float3 v, float2 u, out float3 l, out float3 weight, out float pdf) {
    float3 t, b; basis(s.normal, t, b); float3 vl = float3(dot(v, t), dot(v, b), max(dot(v, s.normal), 1e-4)); float a = max(sq(s.roughness), 0.0004), a2 = a * a;
    float3 h = sampleVndf(vl, a, u), ll = reflect(-vl, h); l = t * ll.x + b * ll.y + s.normal * ll.z; weight = 0; pdf = 0;
    if (ll.z <= 0 || dot(l, s.geoNormal) <= 0) return false;
    float3 f0 = s.f0(); float g1v = ggxG1(vl.z, a2), g2 = 4 * vl.z * ll.z * ggxVis(vl.z, ll.z, a2);
    weight = fresnel(f0, dot(vl, h)) * (g2 / max(g1v, 1e-6)) * energyCompensation(f0, vl.z, s.roughness); pdf = g1v * ggxD(h.z, a2) / (4 * vl.z); return true;
}
// Probability of choosing the specular lobe
float specularProbability(Surface s, float nv) { float sp = luminance(specularAlbedo(s.f0(), nv, s.roughness)), d = luminance(s.diffuseAlbedo()) * (1 - sp); return d <= 0.001 ? 1 : clamp(sp / max(sp + d, 1e-5), 0.1, 0.9); }
#endif
