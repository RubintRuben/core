// Resolves the visibility buffer into a G-buffer with analytic barycentrics and texture gradients.
#include "include/decal.hlsl"
#include "include/weather.hlsl"
struct Push { uint vis, visible, albedo, normal, material, emissive, depth, motion, shifted; };
ConstantBuffer<Push> g : register(b0);
struct Bary { float3 l, ddx, ddy; };
Bary barycentrics(float4 c0, float4 c1, float4 c2, float2 ndc, float2 size) { // perspective correct, with derivatives. Edge functions around the pixel, never divided by a vertex depth: that is zero for a corner beside the camera
    Bary r; const float3 w = float3(c0.w, c1.w, c2.w), x = float3(c0.x, c1.x, c2.x) - ndc.x * w, y = float3(c0.y, c1.y, c2.y) - ndc.y * w, e = x.yzx * y.zxy - y.yzx * x.zxy, ex = (y.yzx * w.zxy - w.yzx * y.zxy) * (2 / size.x), ey = (w.yzx * x.zxy - x.yzx * w.zxy) * (-2 / size.y);
    const float d = e.x + e.y + e.z; r.l = e / d; r.ddx = (e + ex) / (d + ex.x + ex.y + ex.z) - r.l; r.ddy = (e + ey) / (d + ey.x + ey.y + ey.z) - r.l; return r;
}
float2 toPixels(float4 clip) { return float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5) * float2(g_frame.renderW, g_frame.renderH); }
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return;
    Texture2D<uint> visT = ResourceDescriptorHeap[g.vis]; RWTexture2D<float4> oAlb = ResourceDescriptorHeap[g.albedo], oNrm = ResourceDescriptorHeap[g.normal], oMat = ResourceDescriptorHeap[g.material]; RWTexture2D<float3> oEmi = ResourceDescriptorHeap[g.emissive]; RWTexture2D<float> oDep = ResourceDescriptorHeap[g.depth]; RWTexture2D<float2> oMot = ResourceDescriptorHeap[g.motion]; RWTexture2D<float4> oShift = ResourceDescriptorHeap[g.shifted];
    uint id = visT[px]; float2 uvPix = float2(px) + 0.5;
#ifdef GLASS
    if (id == 0) return; // over the G-buffer of everything else
#endif
    if (id == 0) {
        float3 dir = primaryRay(pixelUv(px)); float4 pc = mul(g_frame.prevWorldToClipNoJitter, float4(dir, 0));
        oAlb[px] = 0; oNrm[px] = 0; oMat[px] = float4(1, 0, 0, 0); oEmi[px] = 0; oDep[px] = 0; oShift[px] = 0; oMot[px] = pc.w > 0 ? toPixels(pc) - (uvPix - float2(g_frame.jitterX, g_frame.jitterY)) : 0; return;
    }
    id--; StructuredBuffer<uint2> list = ResourceDescriptorHeap[g.visible]; uint2 v = list[id >> 7]; uint tri = id & 127;
    Instance inst = loadInstance(v.x); Mesh m = loadMesh(inst.mesh); ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(m.buffer)]; Meshlet k = b.Load<Meshlet>(m.meshletOffset + v.y * 32); Geometry geo = loadGeometry(m.geometryOffset + (k.counts >> 16));
    uint pk = b.Load(m.meshletTriangleOffset + (k.triangleOffset + tri) * 4); uint3 idx = uint3(b.Load(m.meshletVertexOffset + (k.vertexOffset + (pk & 0xFF)) * 4), b.Load(m.meshletVertexOffset + (k.vertexOffset + ((pk >> 8) & 0xFF)) * 4), b.Load(m.meshletVertexOffset + (k.vertexOffset + ((pk >> 16) & 0xFF)) * 4));
    float3 l0 = loadPosition(geo, idx.x), l1 = loadPosition(geo, idx.y), l2 = loadPosition(geo, idx.z), p0 = mulPoint(inst.world, l0), p1 = mulPoint(inst.world, l1), p2 = mulPoint(inst.world, l2);
    float2 size = float2(g_frame.renderW, g_frame.renderH), ndc = float2(uvPix.x / size.x * 2 - 1, 1 - uvPix.y / size.y * 2);
    Bary br = barycentrics(mul(g_frame.worldToClip, float4(p0, 1)), mul(g_frame.worldToClip, float4(p1, 1)), mul(g_frame.worldToClip, float4(p2, 1)), ndc, size); float3 w = br.l;
    float3 pos = p0 * w.x + p1 * w.y + p2 * w.z, viewDir = normalize(g_frame.cameraPos.xyz - pos), geoN = safeNormalize(cross(p1 - p0, p2 - p0));
    if (dot(cross(inst.world[0].xyz, inst.world[1].xyz), inst.world[2].xyz) < 0) geoN = -geoN;
    VertexAttrib a0 = loadAttrib(geo, idx.x), a1 = loadAttrib(geo, idx.y), a2 = loadAttrib(geo, idx.z);
    float3 n = mulNormal(inst.world, safeNormalize(octDecode(unpackSnorm16x2(a0.normal)) * w.x + octDecode(unpackSnorm16x2(a1.normal)) * w.y + octDecode(unpackSnorm16x2(a2.normal)) * w.z)); if (dot(n, geoN) < 0) n = -n;
    float3 t = mulVector(inst.world, safeNormalize(octDecode(unpackSnorm16x2(a0.tangent)) * w.x + octDecode(unpackSnorm16x2(a1.tangent)) * w.y + octDecode(unpackSnorm16x2(a2.tangent)) * w.z));
    const uint mi = materialIndex(inst, geo); Material mat = loadMaterial(mi); float2 u0 = materialUv(mat, float2(a0.u, a0.v)), u1 = materialUv(mat, float2(a1.u, a1.v)), u2 = materialUv(mat, float2(a2.u, a2.v)); float bias = exp2(g_frame.mipBias);
    TexFootprint f; f.grad = true; f.lod = 0; f.ddx = (u0 * br.ddx.x + u1 * br.ddx.y + u2 * br.ddx.z) * bias; f.ddy = (u0 * br.ddy.x + u1 * br.ddy.y + u2 * br.ddy.z) * bias;
    SurfaceInput si = (SurfaceInput)0; si.material = mi; si.entity = inst.entity;
#if CORE_CUSTOM
    si.objectPosition = l0 * w.x + l1 * w.y + l2 * w.z; si.posDx = (p0 * br.ddx.x + p1 * br.ddx.y + p2 * br.ddx.z) * bias; si.posDy = (p0 * br.ddy.x + p1 * br.ddy.y + p2 * br.ddy.z) * bias; si.pixelSize = sqrt(length(si.posDx) * length(si.posDy)); si.uvSize = sqrt(length(f.ddx) * length(f.ddy));
#endif
    Surface s = evalSurface(mat, pos, geoN, n, float4(t, (a0.tangent & 1) ? -1.0 : 1.0), u0 * w.x + u1 * w.y + u2 * w.z, f, viewDir, si);
    if (s.translucency < 0) s.translucency = geo.loose ? 0.6 : 0;
#ifdef GLASS
    if (mat.flags & MAT_VEIL) { s.transmission = 1 - saturate(s.alpha); s.ior = max(s.ior, 1.01); }
#endif
    if (g_frame.decalCount && !(inst.flags & INST_SKINNED)) { applyDecals(px, s, (p0 * br.ddx.x + p1 * br.ddx.y + p2 * br.ddx.z) * bias, (p0 * br.ddy.x + p1 * br.ddy.y + p2 * br.ddy.z) * bias); }
    applyWeather(s, sqrt(length(p0 * br.ddx.x + p1 * br.ddx.y + p2 * br.ddx.z) * length(p0 * br.ddy.x + p1 * br.ddy.y + p2 * br.ddy.z)), geo.loose || (mat.flags & MAT_CUSTOM_VERTEX));
    float3 prevPos = mulPoint(inst.prevWorld, loadPrevPosition(geo, idx.x)) * w.x + mulPoint(inst.prevWorld, loadPrevPosition(geo, idx.y)) * w.y + mulPoint(inst.prevWorld, loadPrevPosition(geo, idx.z)) * w.z;
    float4 cc = mul(g_frame.worldToClipNoJitter, float4(pos, 1)), pc = mul(g_frame.prevWorldToClipNoJitter, float4(prevPos, 1));
    oAlb[px] = float4(sqrt(s.baseColor), s.metallic); oNrm[px] = float4(octEncode(s.normal), octEncode(s.geoNormal));
#ifdef GLASS
    bool rim = false; for (int k = 0; k < 8; k++) { const int j = k < 4 ? k : k + 1; const int2 q = int2(px) + int2(j % 3, j / 3) - 1; rim = rim || (all(q >= 0) && q.x < int(g_frame.renderW) && q.y < int(g_frame.renderH) && visT[q] == 0); }
    const bool clear = !rim && s.transmission > 0.5 && ((mat.flags & MAT_VEIL) || ((inst.flags & INST_PANE) && max3(float3(mat.attenuationR, mat.attenuationG, mat.attenuationB)) <= 0)); // through a window one sees the garden, not the window: the upscaler has to follow what is behind, except along the edges of the glass
#else
    const bool clear = false;
#endif
    oMat[px] = float4(s.roughness, s.transmission, s.clearcoat, packIor(s)); oEmi[px] = s.emissive; oDep[px] = cc.w; oShift[px] = float4(prevPos - pos, inst.flags & INST_HELD ? 1 : inst.flags & (INST_LIVE | INST_SKINNED) ? 0.25 : 0); if (!clear) oMot[px] = pc.w > 0 ? clamp(toPixels(pc) - toPixels(cc), -16384, 16384) : 0; // a point that was in the plane of the camera would be infinitely far away
}
