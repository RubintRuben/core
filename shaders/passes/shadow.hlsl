// Draws the shadow atlas: one culling pass and two indirect draws for all views that are due in this frame. The view travels in the top 8 bits of the meshlet number.
// Cut-outs are drawn in the order in which the light meets them: of fifteen twigs behind each other only the first few are tested then, the rest hides behind them.
#include "include/material.hlsl"
struct Push { uint counters, args, chunks, visible, draw, views, pad0, pad1; uint4 ids; }; // ids: numbers of the views, 8 bits each. Not an array: those start at multiples of 16 bytes and take 16 for every element
ConstantBuffer<Push> g : register(b0);
uint viewId(uint r) { return (g.ids[r >> 2] >> ((r & 3) * 8)) & 0xFF; }
ShadowView viewOf(uint r) { StructuredBuffer<ShadowView> b = ResourceDescriptorHeap[g_frame.shadowViews]; return b[viewId(r)]; }
bool inside(ShadowView v, float3 c, float r) {
    const float4 q = mul(v.clip, float4(c, 1)); if (v.info.y > 0) return max(abs(q.x), abs(q.y)) < 1 + r * 2 * v.info.w && r > v.info.x * v.info.z && v.origin.y + q.z * v.info.y - r < v.origin.x; // info.z: smallest radius in texels that is worth drawing
    return q.w > -r && q.w - r < v.origin.w && max(abs(q.x), abs(q.y)) - q.w < r * 1.4143 && r > 0.02;
}
#define SLICES 128 // counters from byte 128 on: how many cut-outs are in each slice of depth, later where the slice starts
uint slice(ShadowView v, float3 c) { const float4 q = mul(v.clip, float4(c, 1)); return clamp(v.info.y > 0 ? ((0.5 - q.z) * v.info.y + 90) * (1.0 / 0.75) : q.w / v.origin.w * SLICES, 0, SLICES - 1); } // sun: from 90 metres in front of the middle to 6 behind it
Mesh shadowMesh(Instance i) { Mesh m = loadMesh(i.mesh); if (m.shadowMesh != NO_INDEX) m = loadMesh(m.shadowMesh); return m; }
[numthreads(1, 1, 1)] void reset() { RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args]; c.Store4(0, 0); a.Store3(0, uint3(0, 1, 1)); for (uint i = 0; i < SLICES; i++) c.Store(128 + i * 4, 0); }
[numthreads(64, 1, 1)] void instances(uint id : SV_DispatchThreadID) {
    if (id >= g_frame.instanceCount) return; const Instance inst = loadInstance(id); if (!(inst.flags & INST_VISIBLE) || !(inst.rayMask & (RAYMASK_SHADOW | RAYMASK_FINE))) return; const bool fine = !(inst.rayMask & RAYMASK_SHADOW); /* grass: only close to the camera and next to lamps */ const Mesh m = shadowMesh(inst); const float3 c = mulPoint(inst.world, m.sphere.xyz); const float r = m.sphere.w * inst.maxScale;
    RWByteAddressBuffer counters = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> chunks = ResourceDescriptorHeap[g.chunks]; const uint n = (m.meshletCount + MESHLET_CHUNK - 1) / MESHLET_CHUNK;
    for (uint k = 0; k < g.views; k++) if ((!fine || viewId(k) < 2 || (viewId(k) >= 6 && viewId(k) != 30)) && inside(viewOf(k), c, r)) { uint at; counters.InterlockedAdd(0, n, at); for (uint i = 0; i < n && at + i < MAX_CHUNKS; i++) chunks[at + i] = uint2(id, i * MESHLET_CHUNK | k << 24); }
}
[numthreads(1, 1, 1)] void prepare() { RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args]; a.Store(0, min(min(c.Load(0), MAX_CHUNKS), 65535)); }
[numthreads(64, 1, 1)] void meshlets(uint i : SV_GroupIndex, uint3 gid : SV_GroupID) {
    RWStructuredBuffer<uint2> chunks = ResourceDescriptorHeap[g.chunks]; const uint2 ch = chunks[gid.x]; const uint k = ch.y >> 24, id = (ch.y & 0xFFFFFF) + i; const Instance inst = loadInstance(ch.x); const Mesh m = shadowMesh(inst); if (id >= m.meshletCount) return;
    ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(m.buffer)]; const Meshlet q = b.Load<Meshlet>(m.meshletOffset + id * 32); const Geometry geo = loadGeometry(m.geometryOffset + (q.counts >> 16)); const Material mat = loadMaterial(materialIndex(inst, geo)); if (mat.flags & MAT_TRANSMISSIVE) return;
    const uint v = viewId(k); if (v == 4 || v == 5) { const bool leaf = geo.loose || (mat.flags & MAT_CUSTOM_VERTEX); if (leaf != (v == 5)) return; } const ShadowView view = viewOf(k); const float4 s = (inst.flags & INST_SKINNED) ? m.sphere : q.sphere; if (!inside(view, mulPoint(inst.world, s.xyz), s.w * inst.maxScale * ((view.info.y > 0 && geo.loose) ? 3 : 1))) return;
    RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> o = ResourceDescriptorHeap[g.visible]; uint at; const uint e = id | k << 24;
    if (mat.flags & (MAT_ALPHA_MASK | MAT_ALPHA_BLEND)) { c.InterlockedAdd(8, 1, at); if (at < MASKED_BASE) { const uint d = slice(view, mulPoint(inst.world, s.xyz)); uint old; c.InterlockedAdd(128 + d * 4, 1, old); o[MASKED_BASE - 1 - at] = uint2(ch.x | d << 25, e); } /* from the end of the other list down, order() and sort() bring them to their place */ } else { c.InterlockedAdd(4, 1, at); if (at < MASKED_BASE) o[at] = uint2(ch.x, e); }
}
[numthreads(1, 1, 1)] void order() { RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args]; uint sum = 0; for (uint i = 0; i < SLICES; i++) { const uint n = c.Load(128 + i * 4); c.Store(128 + i * 4, sum); sum += n; } a.Store3(12, uint3((min(c.Load(8), MASKED_BASE) + 63) / 64, 1, 1)); }
[numthreads(64, 1, 1)] void sort(uint i : SV_DispatchThreadID) { RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> o = ResourceDescriptorHeap[g.visible]; if (i >= min(c.Load(8), MASKED_BASE)) return; const uint2 v = o[MASKED_BASE - 1 - i]; uint at; c.InterlockedAdd(128 + (v.x >> 25) * 4, 1, at); if (at < MAX_VISIBLE_MESHLETS - MASKED_BASE) o[MASKED_BASE + at] = uint2(v.x & 0x1FFFFFF, v.y); }
[numthreads(1, 1, 1)] void draws() { RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args]; const uint2 n = min(c.Load2(4), uint2(MASKED_BASE, MAX_VISIBLE_MESHLETS - MASKED_BASE)); for (uint i = 0; i < 2; i++) a.Store3(24 + i * 12, uint3(min(n[i], 65535), (n[i] + 65534) / 65535, 1)); }

struct VOut { float4 pos : SV_Position;
#ifdef MASKED
    float2 uv : UV;
#endif
};
struct POut { uint view : SV_ViewportArrayIndex;
#ifdef MASKED
    uint material : MATERIAL;
#endif
};
[outputtopology("triangle")] [numthreads(64, 1, 1)] void msMain(uint3 gid : SV_GroupID, uint ti : SV_GroupIndex, out vertices VOut verts[64], out indices uint3 tris[124], out primitives POut prims[124]) {
    ByteAddressBuffer counters = ResourceDescriptorHeap[g.counters]; const uint idx = gid.y * 65535 + gid.x; const bool live = idx < counters.Load(4 + g.draw * 4); StructuredBuffer<uint2> list = ResourceDescriptorHeap[g.visible]; const uint2 v = list[g.draw * MASKED_BASE + (live ? idx : 0)]; const uint k = v.y >> 24;
    const Instance inst = loadInstance(v.x); const Mesh m = shadowMesh(inst); ByteAddressBuffer b = ResourceDescriptorHeap[m.buffer]; const Meshlet q = b.Load<Meshlet>(m.meshletOffset + (v.y & 0xFFFFFF) * 32); const uint nv = live ? q.counts & 0xFF : 0, nt = live ? (q.counts >> 8) & 0xFF : 0; const Geometry geo = loadGeometry(m.geometryOffset + (q.counts >> 16)); SetMeshOutputCounts(nv, nt); const ShadowView view = viewOf(k);
#ifdef MASKED
    const uint mi = materialIndex(inst, geo); const Material mat = loadMaterial(mi);
#endif
    if (ti < nv) { const uint vi = b.Load(m.meshletVertexOffset + (q.vertexOffset + ti) * 4); verts[ti].pos = mul(view.clip, float4(mulPoint(inst.world, loadPosition(geo, vi)), 1));
#ifdef MASKED
        const VertexAttrib a = loadAttrib(geo, vi); verts[ti].uv = materialUv(mat, float2(a.u, a.v));
#endif
    }
    for (uint t = ti; t < nt; t += 64) { const uint p = b.Load(m.meshletTriangleOffset + (q.triangleOffset + t) * 4); tris[t] = uint3(p & 0xFF, (p >> 8) & 0xFF, (p >> 16) & 0xFF); prims[t].view = k;
#ifdef MASKED
        prims[t].material = mi;
#endif
    }
}
#ifdef MASKED
void psMain(VOut i, POut p) {
    const Material m = loadMaterial(p.material); float a = m.baseColor.a; if (m.texBase != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(m.texBase)]; a *= t.SampleLevel(s_wrap, i.uv, max(t.CalculateLevelOfDetail(s_wrap, i.uv), 0)).a; }
#if CORE_CUSTOM
    if (m.flags & MAT_CUSTOM_ALPHA) { SurfaceInput s = (SurfaceInput)0; s.uv = i.uv; s.position = 0; s.time = g_frame.prevCameraPos.w; s.uvSize = 1.0 / 512; s.pixelSize = 0.01; s.material = p.material; a = customAlpha(customId(m.flags), a, s); }
#endif
    if (a < ((m.flags & MAT_ALPHA_MASK) ? m.alphaCutoff : 0.5)) discard;
}
#endif
