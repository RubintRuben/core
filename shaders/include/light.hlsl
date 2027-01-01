// Direct lighting: sun, analytic lights and emissive meshes.
#ifndef CORE_LIGHT_HLSL
#define CORE_LIGHT_HLSL
#include "include/rt.hlsl"
#include "include/sky.hlsl"

struct LightSample { float3 dir; float dist; float3 irradiance; }; // irradiance at normal incidence
static bool g_stored = false; // asked for light that is kept: lamps that move or change do not belong there
bool isFlash(Light l) { return l.type != LIGHT_MESH && l.thick < 0 && (g_stored || l.thick > -1.5); } // it has just gone on and may be the flash of a shot (RenderScene::watchLights): it shines, but nothing remembers it. Light that goes round would forget everything else for two pictures of it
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
// A glowing box: its faces k = 0, 1, 2 that look at p. q = the middle of the face as seen from p, t and b = its half edges, cross(t, b) points out of it
bool boxFace(Light L, float3 to, uint k, out float3 q, out float3 t, out float3 b) {
    const float3 A = float3(L.ax, L.ay, L.az), B = float3(L.bx, L.by, L.bz), C = normalize(cross(A, B)) * L.thick; q = to; t = k == 0 ? A : k == 1 ? B : C; b = k == 0 ? B : k == 1 ? C : A; if (k > 0 && L.thick < 1e-5) return false;
    const float3 n = normalize(cross(t, b)); const float s = -dot(to, n), h = k == 0 ? L.thick : length(k == 1 ? A : B); if (L.shape == SHAPE_PANE ? s <= 1e-5 : abs(s) <= h + 1e-5) return false; const float side = s > 0 ? 1 : -1; q = to + n * (h * side); t *= side; return true;
}
float3 boxRadiance(Light L) { const float a = length(float3(L.ax, L.ay, L.az)), b = length(float3(L.bx, L.by, L.bz)); return float3(L.dy, L.dz, L.cosOuter) / max(L.shape == SHAPE_PANE ? a * b : 2 * (a * b + (a + b) * L.thick), 1e-9); }
// A point on it: larger faces more often. Returns how much of the sphere around p a point stands for (its area times cosine through distance squared), 0 = nothing looks this way
float boxPoint(Light L, float3 to, float3 gn, float2 u, out float3 d) {
    float sum = 0, w1 = 1; float3 q1 = to, t1 = 0, b1 = 0; for (uint k = 0; k < 3; k++) { float3 q, t, b; if (!boxFace(L, to, k, q, t, b)) continue; const float d2 = max(dot(q, q), 1e-6), w = -dot(q, cross(t, b)) / (d2 * sqrt(d2)); if (w <= 0) continue; sum += w; const float a = w / sum; if (u.x < a) { u.x /= a; q1 = q; t1 = t; b1 = b; w1 = w; } else u.x = (u.x - a) / max(1 - a, 1e-6); }
    const float3 off = t1 * (u.x * 2 - 1) + b1 * (u.y * 2 - 1); d = q1 + off; if (dot(d, gn) < 0) d = q1 - off; if (sum <= 0) return 0; const float d2 = max(dot(d, d), 1e-6); return max(-dot(d, cross(t1, b1)), 0) * 4 / (d2 * sqrt(d2)) * sum / w1;
}
LightSample sampleLight(Light L, uint prim, float3 p, float2 u) {
    if (L.type == LIGHT_MESH && !L.shape) return sampleMeshLight(L, prim, p, u);
    if (L.type == LIGHT_MESH) {
        LightSample m; const float3 to = float3(L.px, L.py, L.pz) - p; if (L.shape != SHAPE_BALL) { float3 d; const float k = boxPoint(L, to, 0, u, d); m.dist = length(d); m.dir = d / max(m.dist, 1e-6); m.dist = max(m.dist - 0.002, 0); m.irradiance = boxRadiance(L) * k; return m; }
        float3 t, b; basis(normalize(1e-6 - to), t, b); const float2 k = diskSample(u) * L.radius; const float3 d = to + t * k.x + b * k.y; const float a = max(length(d), 1e-6); m.dir = d / a; const float c = dot(to, m.dir), h = c * c - dot(to, to) + sq(L.radius); m.dist = clamp(h > 0 ? c - sqrt(h) - 0.002 : a, 0, a); m.irradiance = float3(L.dy, L.dz, L.cosOuter) / max(dot(to, to), sq(L.radius)); return m;
    }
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
#define LAMPS_LISTED 32u    // LIGHT_TILE_SLOTS * 4, lamps of a tile that are computed one by one (passes/lamps.hlsl)
uint lightTilesX() { return (uint(g_frame.renderW) + 15) / 16; }
LightPick pickTileLight(uint buffer, uint2 px, inout Rng rng) { // from a tile nearby, not always the same one, so that the tiles do not show
    StructuredBuffer<uint4> t = ResourceDescriptorHeap[buffer]; const int2 last = int2(lightTilesX(), (uint(g_frame.renderH) + 15) / 16) - 1, tile = clamp(int2(floor((float2(px) + 0.5) / 16 + float2(rng.white(), rng.white()) - 0.5)), 0, last);
    const uint4 e = t[(tile.y * (last.x + 1) + tile.x) * LIGHT_TILE_SLOTS + min(uint(rng.white() * LIGHT_TILE_SLOTS), LIGHT_TILE_SLOTS - 1)]; LightPick k; k.light = min(e.x, g_frame.lightCount - 1); k.prim = e.y; k.invPdf = asfloat(e.z); k.L = loadLight(k.light); return k;
}
void pickTriangle(inout LightPick k, inout Rng rng) { // a uniform triangle for mesh lights
    if (k.L.type != LIGHT_MESH || k.L.shape) return; Mesh m = loadMesh(loadInstance(k.L.extra).mesh); uint n = max(loadGeometry(m.geometryOffset + asuint(k.L.dx)).triangleCount, 1); k.prim = min(uint(rng.white() * n), n - 1); k.invPdf *= n;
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
            for (uint i = 0; i < M; i++) { LightPick q = pickLight(rng); if (isFlash(q.L) || !lightMatters(q.L, p, n, n, 0, 0)) continue; pickTriangle(q, rng); LightSample s = sampleLight(q.L, q.prim, p, float2(rng.white(), rng.white())); s.irradiance *= saturate(dot(n, s.dir)); float t = luminance(s.irradiance), w = t * q.invPdf / M; wSum += w; if (rng.white() * wSum < w) { l = s.dir; dist = s.dist * 0.999; e = s.irradiance; sel = t; } }
            e *= sel > 0 ? wSum / sel : 0;
        }
        if (max3(e) > 0 && dot(gn, l) > 0 && !traceShadow(o, l, dist, rng.white())) { if (k == 0) sun = e * INV_PI; else sum += e * INV_PI; }
    }
    return sum;
}
// Lamps that move or change are not part of the light that is kept: this is theirs, without any chance. Irradiance / pi
float3 liveDirect(float3 p, float3 n) {
    float3 sum = 0; if (g_frame.liveLamps.x == NO_INDEX) return 0; const float3 o = offsetRay(p, n); for (uint k = 0; k < 4 && g_frame.liveLamps[k] != NO_INDEX; k++) { const Light L = loadLight(g_frame.liveLamps[k]); if (L.thick >= 0 || !lightMatters(L, p, n, n, 0, 0)) continue; const LightSample s = sampleLight(L, 0, p, 0.5); const float c = dot(n, s.dir); if (c > 0 && max3(s.irradiance) > 0 && !traceShadow(o, s.dir, s.dist * 0.999, 0.5)) sum += s.irradiance * c * INV_PI; } return sum;
}
#endif
