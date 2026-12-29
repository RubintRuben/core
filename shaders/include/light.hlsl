// Direct lighting: sun, analytic lights and emissive meshes.
#ifndef CORE_LIGHT_HLSL
#define CORE_LIGHT_HLSL
#include "include/rt.hlsl"
#include "include/sky.hlsl"

struct LightSample { float3 dir; float dist; float3 irradiance; }; // irradiance at normal incidence
Light loadLight(uint i) { StructuredBuffer<Light> b = ResourceDescriptorHeap[g_frame.lights]; return b[i]; }
LightSample sampleMeshLight(Light L, uint prim, float3 p, float2 u) { // one triangle of an emissive mesh; follows the LOD and the animation of the instance
    LightSample s; s.dir = float3(0, 1, 0); s.dist = 0; s.irradiance = 0;
    Instance inst = loadInstance(L.extra); Mesh mesh = loadMesh(inst.mesh); uint gi = asuint(L.dx); if (gi >= mesh.geometryCount) return s;
    Geometry g = loadGeometry(mesh.geometryOffset + gi); if (prim >= g.triangleCount) return s; uint3 idx = loadIndices(g, prim);
    float3 p0 = mulPoint(inst.world, loadPosition(g, idx.x)), e1 = mulPoint(inst.world, loadPosition(g, idx.y)) - p0, e2 = mulPoint(inst.world, loadPosition(g, idx.z)) - p0;
    float r = sqrt(u.x); float3 w = float3(1 - r, r * (1 - u.y), r * u.y), q = p0 + e1 * w.y + e2 * w.z, cr = cross(e1, e2);
    if (dot(cross(inst.world[0].xyz, inst.world[1].xyz), inst.world[2].xyz) < 0) cr = -cr;
    float3 d = q - p; float d2 = max(dot(d, d), 1e-6); s.dist = sqrt(d2); s.dir = d / s.dist;
    Material m = loadMaterial(materialIndex(inst, g)); float c = -0.5 * dot(cr, s.dir); if (m.flags & MAT_DOUBLE_SIDED) c = abs(c); if (c <= 0) return s; // c = area * cos
    float3 e = float3(m.emissiveR, m.emissiveG, m.emissiveB);
    if (m.texEmissive != NO_INDEX) { VertexAttrib a0 = loadAttrib(g, idx.x), a1 = loadAttrib(g, idx.y), a2 = loadAttrib(g, idx.z); Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(m.texEmissive)]; e *= t.SampleLevel(s_wrap, materialUv(m, float2(a0.u, a0.v) * w.x + float2(a1.u, a1.v) * w.y + float2(a2.u, a2.v) * w.z), 2).rgb; }
    s.irradiance = e * c / d2; return s;
}
LightSample sampleLight(Light L, uint prim, float3 p, float2 u) {
    if (L.type == LIGHT_MESH) return sampleMeshLight(L, prim, p, u);
    LightSample s; float3 P = float3(L.px, L.py, L.pz), C = float3(L.cr, L.cg, L.cb), D = float3(L.dx, L.dy, L.dz); float3 q = P;
    if (L.type <= LIGHT_SPOT) { if (L.radius > 0) { float3 t, b; basis(normalize(p - P + 1e-6), t, b); float2 d = diskSample(u) * L.radius; q += t * d.x + b * d.y; } }
    else { float3 t = octDecode(unpackSnorm16x2(L.extra)), b = cross(D, t); q += t * (u.x * 2 - 1) * L.cosInner + b * (u.y * 2 - 1) * L.cosOuter; }
    float3 d = q - p; float d2 = max(dot(d, d), 1e-6); s.dist = sqrt(d2); s.dir = d / s.dist; float att = 1 / max(d2, L.type <= LIGHT_SPOT ? L.radius * L.radius * 0.25 + 1e-4 : 1e-4);
    if (L.type == LIGHT_RECT) att *= saturate(-dot(s.dir, D));
    if (L.type == LIGHT_SPOT) att *= sq(saturate((-dot(s.dir, D) - L.cosOuter) / max(L.cosInner - L.cosOuter, 1e-4)));
    att *= sq(saturate(1 - sq(d2 / sq(max(L.range, 1e-3))))); // windowed inverse square falloff
    s.irradiance = C * att; return s;
}
void lightBounds(Light L, out float3 c, out float r) { // a sphere around the light source
    c = float3(L.px, L.py, L.pz); r = L.radius; if (L.type == LIGHT_RECT) r = length(float2(L.cosInner, L.cosOuter));
}
bool asLamp(inout Light L) { // for lighting = Fast: small glowing things count as round lamps, without any noise. Large ones are left to the rays that hit them
    if (L.type != LIGHT_MESH) return true; if (L.cosInner <= 0) return false; L.type = LIGHT_SPHERE; L.cr = L.dy; L.cg = L.dz; L.cb = L.cosOuter; return true;
}
// Can this light be seen at p at all, at the current exposure? In daylight most lamps cannot, and looking at one costs far more than this test.
// f0 and alpha describe the highlight of the surface; f0 = 0 leaves it out.
bool lightMatters(Light L, float3 p, float3 n, float3 v, float f0, float alpha);
bool lampsReach(float3 p) { // does any lamp shine as far as here? A few small lamps in a room must not cost anything in the forest around it
    if (g_frame.lightCount == 0) return false; if (g_frame.lightCount > 16) return true; for (uint i = 0; i < g_frame.lightCount; i++) if (lightMatters(loadLight(i), p, 0, 0, 0, 0)) return true; return false;
}
bool lightMatters(Light L, float3 p, float3 n, float3 v, float f0, float alpha) {
    float3 c; float r; lightBounds(L, c, r);
    const float a = distance(p, c); if (L.type != LIGHT_MESH && a > L.range + r) return false; const float d = max(a - r, r * 0.5 + 0.01); float gain = 1;
    if (f0 > 0) { const float a2 = sq(alpha + 0.5 * r / d + 0.02), nh = saturate(dot(n, normalize((c - p) / a + v))); gain += f0 * 2 * a2 / sq(nh * nh * (a2 - 1) + 1); } // GGX, widened by the size of the light and some margin
    return max3(float3(L.cr, L.cg, L.cb)) * g_frame.exposure * gain > 0.008 * min(1, 8.0 / g_frame.lightCount) * d * d;
}
struct AliasEntry { float probability; uint alias; float pdf; float pad; };
struct LightPick { uint light, prim; float invPdf; Light L; };
LightPick pickLight(inout Rng rng) { // power proportional, O(1)
    StructuredBuffer<AliasEntry> t = ResourceDescriptorHeap[g_frame.lightCdf]; uint i = min(uint(rng.white() * g_frame.lightCount), g_frame.lightCount - 1); AliasEntry e = t[i]; if (rng.white() >= e.probability) { i = e.alias; e = t[i]; }
    LightPick k; k.light = i; k.prim = 0; k.invPdf = 1 / max(e.pdf, 1e-12); k.L = loadLight(i); return k;
}
#define LIGHT_TILE_SLOTS 8 // see passes/lighttiles.hlsl
uint lightTilesX() { return (uint(g_frame.renderW) + 15) / 16; }
LightPick pickTileLight(uint buffer, uint2 px, inout Rng rng) { // from a tile nearby, not always the same one, so that the tiles do not show
    StructuredBuffer<uint4> t = ResourceDescriptorHeap[buffer]; const int2 last = int2(lightTilesX(), (uint(g_frame.renderH) + 15) / 16) - 1, tile = clamp(int2(floor((float2(px) + 0.5) / 16 + float2(rng.white(), rng.white()) - 0.5)), 0, last);
    const uint4 e = t[(tile.y * (last.x + 1) + tile.x) * LIGHT_TILE_SLOTS + min(uint(rng.white() * LIGHT_TILE_SLOTS), LIGHT_TILE_SLOTS - 1)]; LightPick k; k.light = min(e.x, g_frame.lightCount - 1); k.prim = e.y; k.invPdf = asfloat(e.z); k.L = loadLight(k.light); return k;
}
void pickTriangle(inout LightPick k, inout Rng rng) { // a uniform triangle for mesh lights
    if (k.L.type != LIGHT_MESH) return; Mesh m = loadMesh(loadInstance(k.L.extra).mesh); uint n = max(loadGeometry(m.geometryOffset + asuint(k.L.dx)).triangleCount, 1); k.prim = min(uint(rng.white() * n), n - 1); k.invPdf *= n;
}
float3 sunDirectionSample(float2 u) { float r = g_frame.sunColor.w; if (r <= 0) return g_frame.sunDirection.xyz; float3 t, b; basis(g_frame.sunDirection.xyz, t, b); float2 d = diskSample(u) * r; return normalize(g_frame.sunDirection.xyz + t * d.x + b * d.y); }
bool sunEnabled() { return g_frame.sunDirection.y > -0.05 && max3(g_frame.sunColor.rgb) > 0; }

// Irradiance / pi arriving at a diffuse receiver from one resampled local light, and from the sun. Used at secondary hits.
float3 directIrradiance(float3 p, float3 n, float3 gn, inout Rng rng, bool sunOnly, out float3 sun) {
    float3 o = offsetRay(p, gn), sum = 0; sun = 0;
    for (uint k = 0; k < (sunOnly ? 1 : 2); k++) { // 0 = sun, 1 = local lights; one shared shadow ray keeps the shader small
        float3 l = n, e = 0; float dist = FLT_BIG;
        if (k == 0) { if (sunEnabled()) { l = sunDirectionSample(rng.next2()); e = g_frame.sunColor.rgb * saturate(dot(n, l)); } }
        else if (g_frame.lightCount > 0) {
            const uint M = g_frame.meshLightCount ? 4 : min(g_frame.lightCount, 4); float wSum = 0, sel = 0;
            for (uint i = 0; i < M; i++) { LightPick q = pickLight(rng); if (!lightMatters(q.L, p, n, n, 0, 0)) continue; pickTriangle(q, rng); LightSample s = sampleLight(q.L, q.prim, p, float2(rng.white(), rng.white())); s.irradiance *= saturate(dot(n, s.dir)); float t = luminance(s.irradiance), w = t * q.invPdf / M; wSum += w; if (rng.white() * wSum < w) { l = s.dir; dist = s.dist * 0.999; e = s.irradiance; sel = t; } }
            e *= sel > 0 ? wSum / sel : 0;
        }
        if (max3(e) > 0 && dot(gn, l) > 0 && !traceShadow(o, l, dist, rng.white())) { if (k == 0) sun = e * INV_PI; else sum += e * INV_PI; }
    }
    return sum;
}
#endif
