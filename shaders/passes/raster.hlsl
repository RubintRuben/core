// Mesh shader visibility buffer. Pixel value = (visible meshlet index << 7 | triangle) + 1, 0 = background.
#include "include/material.hlsl"
struct Push { uint counters, visible, draw, pad; };
ConstantBuffer<Push> g : register(b0);
struct VOut { float4 pos : SV_Position;
#ifdef MASKED
    float2 uv : UV;
#endif
};
struct POut { uint id : ID;
#ifdef MASKED
    uint material : MATERIAL;
#endif
};
[outputtopology("triangle")] [numthreads(64, 1, 1)]
void msMain(uint3 gid : SV_GroupID, uint ti : SV_GroupIndex, out vertices VOut verts[64], out indices uint3 tris[124], out primitives POut prims[124]) {
    ByteAddressBuffer counters = ResourceDescriptorHeap[g.counters]; uint idx = gid.y * 65535 + gid.x;
    bool live = idx < counters.Load(64 + g.draw * 4); uint vis = counters.Load(16 + g.draw * 4) + (live ? idx : 0); StructuredBuffer<uint2> list = ResourceDescriptorHeap[g.visible]; uint2 v = list[vis];
    Instance inst = loadInstance(v.x); Mesh m = loadMesh(inst.mesh); ByteAddressBuffer b = ResourceDescriptorHeap[m.buffer]; Meshlet k = b.Load<Meshlet>(m.meshletOffset + v.y * 32);
    uint nv = live ? k.counts & 0xFF : 0, nt = live ? (k.counts >> 8) & 0xFF : 0; Geometry geo = loadGeometry(m.geometryOffset + (k.counts >> 16)); SetMeshOutputCounts(nv, nt);
    bool flip = dot(cross(inst.world[0].xyz, inst.world[1].xyz), inst.world[2].xyz) < 0; // mirrored instances
#ifdef MASKED
    uint mi = materialIndex(inst, geo); Material mat = loadMaterial(mi);
#endif
    if (ti < nv) {
        uint vi = b.Load(m.meshletVertexOffset + (k.vertexOffset + ti) * 4); float3 p = mulPoint(inst.world, loadPosition(geo, vi)); verts[ti].pos = mul(g_frame.worldToClip, float4(p, 1));
#ifdef MASKED
        VertexAttrib a = loadAttrib(geo, vi); verts[ti].uv = materialUv(mat, float2(a.u, a.v));
#endif
    }
    for (uint t = ti; t < nt; t += 64) {
        uint p = b.Load(m.meshletTriangleOffset + (k.triangleOffset + t) * 4); uint3 i = uint3(p & 0xFF, (p >> 8) & 0xFF, (p >> 16) & 0xFF); tris[t] = flip ? i.xzy : i; prims[t].id = (vis << 7 | t) + 1;
#ifdef MASKED
        prims[t].material = mi;
#endif
    }
}
#ifdef MASKED
uint psMain(VOut i, POut p) : SV_Target {
    Material m = loadMaterial(p.material); if (!(m.flags & (MAT_ALPHA_MASK | MAT_ALPHA_BLEND)) || (g.draw == 4 && (m.flags & MAT_VEIL))) return p.id;
    float a = m.baseColor.a, small = 0; if (m.texBase != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(m.texBase)]; a *= t.SampleBias(s_aniso, i.uv, g_frame.mipBias).a; small = smoothstep(1.2, 2.6, t.CalculateLevelOfDetail(s_aniso, i.uv) + g_frame.mipBias); }
#if CORE_CUSTOM
    const float2 dx = ddx(i.uv), dy = ddy(i.uv); if (m.flags & MAT_CUSTOM_ALPHA) { SurfaceInput s = (SurfaceInput)0; s.uv = i.uv; s.position = worldFromDepth(uint2(i.pos.xy), i.pos.w); s.time = g_frame.prevCameraPos.w; s.uvDx = dx; s.uvDy = dy; s.uvSize = sqrt(length(dx) * length(dy)); s.pixelSize = i.pos.w * g_frame.pixelSpread; s.primary = true; s.material = p.material; a = customAlpha(customId(m.flags), a, s); }
#endif
    if (m.flags & MAT_ALPHA_MASK) { // far away a pixel holds many needles: as much of it is there as they cover, instead of all or nothing, which turned twigs into flat boards
        const float turn = frac(52.9829189 * frac(dot(floor(i.pos.xy) + 5.588238 * (g_frame.frameIndex & 63), float2(0.06711056, 0.00583715)))); if (a < lerp(m.alphaCutoff, lerp(0.12, 0.95, turn), small)) discard; }
    else { /* evenly spread dots, in the picture as well as over time: they melt into a clean surface within a few frames. Another material has another pattern, or one pane would hide exactly behind the other */ const float2 q = floor(i.pos.xy) + 5.588238 * (g_frame.frameIndex & 63); if (a < max(frac(52.9829189 * frac(dot(q, float2(0.06711056, 0.00583715))) + p.material * 0.61803399), 1e-3)) discard; }
    return p.id;
}
#else
uint psMain(POut p) : SV_Target { return p.id; }
#endif
