// Vertex fetch, material evaluation and the surface description used by every lighting pass.
#ifndef CORE_MATERIAL_HLSL
#define CORE_MATERIAL_HLSL
#include "include/common.hlsl"

#define SURF_LIGHT 0x80000000u // emission of this hit is also sampled as a light
#define SURF_BULB 0x40000000u  // with lighting = Fast as well
#define SURF_LOOSE 0x8000u     // a leaf or a blade, see Geometry.loose
struct Surface {
    float3 position, normal, geoNormal; // normals face the viewer
    float3 baseColor, emissive;
    float metallic, roughness, transmission, ior, alpha;
    float clearcoat, clearcoatRoughness; float3 attenuation; uint flags; bool frontFace; float translucency; // 0..1 light that comes through a leaf, paper or cloth from the other side
    float3 diffuseAlbedo() { return baseColor * (1 - metallic) * (1 - transmission); }
    float3 f0() { return lerp(sq((ior - 1) / (ior + 1)).xxx, baseColor, metallic); }
};
// The channel of the refractive index also holds the translucency: nothing has both
float packIor(Surface s) { return s.transmission <= 0 && s.metallic < 0.5 && (s.translucency > 0.02 || (s.flags & SURF_LOOSE)) ? 0.62 + 0.38 * clamp(s.translucency, 0.03, 1) : saturate((s.ior - 1) / 1.5); }
void unpackIor(float w, float transmission, out float ior, out float translucency) { const bool leaf = transmission <= 0 && w > 0.62; translucency = leaf ? (w - 0.62) / 0.38 : 0; ior = leaf ? 1.4 : 1 + w * 1.5; }
struct TexFootprint { float2 ddx, ddy; float lod; bool grad; }; // gradients for primary hits, ray cone LOD for secondary hits
float4 sampleTex(uint tex, float2 uv, TexFootprint f) {
    Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(tex)];
    return f.grad ? t.SampleGrad(s_aniso, uv, f.ddx, f.ddy) : t.SampleLevel(s_wrap, uv, f.lod);
}
#include "include/custom.hlsl"
struct Triangle { uint3 idx; float3 p[3]; };
uint3 loadIndices(Geometry g, uint prim) { ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(g.indexBuffer)]; return b.Load3(g.indexOffset + prim * 12); }
float3 loadPosition(Geometry g, uint i) { ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(g.vertexBuffer)]; return asfloat(b.Load3(g.positionOffset + i * 12)); }
float3 loadPrevPosition(Geometry g, uint i) { ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(g.vertexBuffer)]; return asfloat(b.Load3((g.prevPositionOffset == NO_INDEX ? g.positionOffset : g.prevPositionOffset) + i * 12)); }
VertexAttrib loadAttrib(Geometry g, uint i) { ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(g.vertexBuffer)]; uint4 v = b.Load4(g.attribOffset + i * 16); VertexAttrib a; a.normal = v.x; a.tangent = v.y; a.u = asfloat(v.z); a.v = asfloat(v.w); return a; }
float2 materialUv(Material m, float2 uv) { return uv * float2(m.uvScaleX, m.uvScaleY) + float2(m.uvOffsetX, m.uvOffsetY); }

// Evaluates textures and builds the shading frame. viewDir points away from the surface.
// i: only for materials with a project shader; the caller fills in the ids, objectPosition and the footprint
Surface evalSurface(Material m, float3 pos, float3 geoN, float3 n, float4 tangent, float2 uv, TexFootprint f, float3 viewDir, SurfaceInput i) {
    Surface s; s.position = pos; s.flags = m.flags; s.translucency = -1; /* < 0: leaves and blades 0.6, everything else 0 */
    float4 base = m.baseColor; if (m.texBase != NO_INDEX) base *= sampleTex(m.texBase, uv, f);
    float2 mr = float2(m.roughness, m.metallic); if (m.texOrm != NO_INDEX) mr *= sampleTex(m.texOrm, uv, f).gb;
    s.emissive = float3(m.emissiveR, m.emissiveG, m.emissiveB); if (m.texEmissive != NO_INDEX) s.emissive *= sampleTex(m.texEmissive, uv, f).rgb;
    s.baseColor = saturate(base.rgb); s.alpha = base.a; s.roughness = clamp(mr.x, 0.02, 1); s.metallic = saturate(mr.y);
    s.transmission = m.transmission * (1 - s.metallic); s.ior = m.ior; s.clearcoat = m.clearcoat; s.clearcoatRoughness = max(m.clearcoatRoughness, 0.02); s.attenuation = float3(m.attenuationR, m.attenuationG, m.attenuationB);
    s.frontFace = dot(geoN, viewDir) >= 0; if (!s.frontFace && !(m.flags & MAT_DOUBLE_SIDED)) s.emissive = 0; // single sided materials glow on the outside only
    if (!s.frontFace) { geoN = -geoN; n = -n; }
    if (m.texNormal != NO_INDEX) {
        float2 xy = (sampleTex(m.texNormal, uv, f).xy * 2 - 1) * m.normalScale; float z = sqrt(saturate(1 - dot(xy, xy)));
        float3 t = tangent.xyz - n * dot(n, tangent.xyz);
        if (dot(t, t) > 1e-8) { t = normalize(t); float3 b = cross(n, t) * tangent.w * (s.frontFace ? 1 : -1); n = normalize(t * xy.x + b * xy.y + n * z); }
    }
#if CORE_CUSTOM
    if (customId(m.flags)) {
        i.uv = uv; i.position = pos; i.normal = n; i.geoNormal = geoN; i.tangent = tangent; i.viewDir = viewDir; i.time = g_frame.prevCameraPos.w; i.uvDx = f.ddx; i.uvDy = f.ddy; i.primary = f.grad; s.normal = n; s.geoNormal = geoN;
        customSurface(customId(m.flags), s, i); n = s.normal; s.baseColor = saturate(s.baseColor); s.roughness = clamp(s.roughness, 0.02, 1); s.metallic = saturate(s.metallic); s.emissive = max(s.emissive, 0); s.transmission = saturate(s.transmission); if (!isFinite3(n)) n = geoN;
    }
#endif
    if (g_frame.flags & FRAME_FLAG_WHITE) { s.baseColor = 0.7; s.metallic = 0; s.roughness = 0.8; s.transmission = 0; s.clearcoat = 0; s.normal = n = geoN; }
    // keep the shading normal usable from this view direction
    float nv = dot(n, viewDir); if (nv < 0.02) n = normalize(n + viewDir * (0.02 - nv));
    s.normal = n; s.geoNormal = geoN; return s;
}

// Place of a ray hit for the radiance cache, without running the material; the normal is 0 for leaves. through: colour of what lies behind clear glass and water
static bool g_behind; // the last hitPlace was the back of something closed
void hitPlace(uint instanceId, uint geometryIndex, uint prim, float3 rayDir, out float3 geoN, out uint flags, out float3 through) {
    const Instance inst = loadInstance(instanceId); const Geometry g = loadGeometry(loadMesh(inst.mesh).rayGeometryOffset + geometryIndex);
    const Material m = loadMaterial(materialIndex(inst, g)); flags = m.flags; through = (m.flags & MAT_TRANSMISSIVE) && m.transmission > 0.5 ? m.baseColor.rgb : 0; geoN = 0; g_behind = false; if (g.loose) return;
    const uint3 idx = loadIndices(g, prim); const float3 p0 = loadPosition(g, idx.x); geoN = safeNormalize(cross(mulVector(inst.world, loadPosition(g, idx.y) - p0), mulVector(inst.world, loadPosition(g, idx.z) - p0))); if (dot(geoN, rayDir) > 0) { geoN = -geoN; g_behind = true; } if (dot(cross(inst.world[0].xyz, inst.world[1].xyz), inst.world[2].xyz) < 0) g_behind = !g_behind; if (flags & (MAT_DOUBLE_SIDED | MAT_TRANSMISSIVE)) g_behind = false;
}
// Surface at a ray hit. coneWidth = ray cone width at the hit for texture LOD selection.
Surface surfaceFromHit(uint instanceId, uint geometryIndex, uint prim, float2 bary, float3 rayDir, float coneWidth) {
    Instance inst = loadInstance(instanceId); Mesh mesh = loadMesh(inst.mesh); Geometry g = loadGeometry(mesh.rayGeometryOffset + geometryIndex);
    uint3 idx = loadIndices(g, prim); float3 w = float3(1 - bary.x - bary.y, bary);
    float3 p0 = mulPoint(inst.world, loadPosition(g, idx.x)), p1 = mulPoint(inst.world, loadPosition(g, idx.y)), p2 = mulPoint(inst.world, loadPosition(g, idx.z));
    VertexAttrib a0 = loadAttrib(g, idx.x), a1 = loadAttrib(g, idx.y), a2 = loadAttrib(g, idx.z);
    float3 cr = cross(p1 - p0, p2 - p0); float area2 = length(cr); float3 geoN = area2 > 0 ? cr / area2 : -rayDir;
    float3 det = cross(inst.world[0].xyz, inst.world[1].xyz); if (dot(det, inst.world[2].xyz) < 0) geoN = -geoN;
    float3 n = octDecode(unpackSnorm16x2(a0.normal)) * w.x + octDecode(unpackSnorm16x2(a1.normal)) * w.y + octDecode(unpackSnorm16x2(a2.normal)) * w.z;
    n = mulNormal(inst.world, safeNormalize(n)); if (dot(n, geoN) < 0) n = -n;
    float3 t = octDecode(unpackSnorm16x2(a0.tangent)) * w.x + octDecode(unpackSnorm16x2(a1.tangent)) * w.y + octDecode(unpackSnorm16x2(a2.tangent)) * w.z;
    const uint mi = materialIndex(inst, g); Material m = loadMaterial(mi);
    float2 uv0 = float2(a0.u, a0.v), uv1 = float2(a1.u, a1.v), uv2 = float2(a2.u, a2.v), uv = uv0 * w.x + uv1 * w.y + uv2 * w.z;
    TexFootprint f; f.grad = false; f.ddx = f.ddy = 0;
    float2 e1 = (uv1 - uv0) * float2(m.uvScaleX, m.uvScaleY), e2 = (uv2 - uv0) * float2(m.uvScaleX, m.uvScaleY); float uvArea2 = abs(e1.x * e2.y - e1.y * e2.x);
    f.lod = 0.5 * log2(max(uvArea2, 1e-12) / max(area2, 1e-12)) + m.lodOffset + log2(max(coneWidth, 1e-7) / max(abs(dot(geoN, rayDir)), 0.1));
    SurfaceInput i = (SurfaceInput)0; i.material = mi; i.entity = inst.entity;
#if CORE_CUSTOM
    i.objectPosition = loadPosition(g, idx.x) * w.x + loadPosition(g, idx.y) * w.y + loadPosition(g, idx.z) * w.z; i.pixelSize = coneWidth / max(abs(dot(geoN, rayDir)), 0.1); i.uvSize = exp2(f.lod - m.lodOffset);
#endif
    Surface s = evalSurface(m, p0 * w.x + p1 * w.y + p2 * w.z, geoN, n, float4(mulVector(inst.world, safeNormalize(t)), (a0.tangent & 1) ? -1.0 : 1.0), materialUv(m, uv), f, -rayDir, i);
    if ((inst.flags & INST_LIGHT) && max3(s.emissive) > 0) s.flags |= inst.flags & INST_BULB ? SURF_LIGHT | SURF_BULB : SURF_LIGHT; if (g.loose) s.flags |= SURF_LOOSE; return s;
}
#endif
