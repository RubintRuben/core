// GPU driven two phase occlusion culling. Phase 1 tests against last frame's depth pyramid, phase 2 re-tests what was rejected against the new one.
#include "include/common.hlsl"
struct Push { uint counters, args, chunks, visible, occluded, hzb, phase, pad; };
ConstantBuffer<Push> g : register(b0);
#define C_CHUNKS 0
#define C_OPAQUE 4
#define C_MASKED 8
#define C_OCCLUDED 12
#define C_FIRST 16   // first visible index per draw: p1 opaque, p1 masked, p2 opaque, p2 masked, glass
#define C_COUNT 64   // meshlet count per draw
#define C_GLASS 96   // with lighting = Fast water and glass are drawn over the finished picture

bool frustumVisible(float3 c, float r) { bool v = true; for (int i = 0; i < 4; i++) v = v && dot(g_frame.frustum[i], float4(c, 1)) > -r; return v; }

// Conservative screen bounds of a view space sphere (Mara & McGuire 2013). Returns false when it crosses the near plane.
bool projectSphere(float3 c, float r, float nearZ, float p00, float p11, out float4 uvBox) {
    uvBox = 0; c.z = -c.z; if (c.z < r + nearZ) return false;
    float3 cr = c * r; float czr2 = c.z * c.z - r * r, vx = sqrt(c.x * c.x + czr2), vy = sqrt(c.y * c.y + czr2);
    float minx = (vx * c.x - cr.z) / (vx * c.z + cr.x), maxx = (vx * c.x + cr.z) / (vx * c.z - cr.x), miny = (vy * c.y - cr.z) / (vy * c.z + cr.y), maxy = (vy * c.y + cr.z) / (vy * c.z - cr.y);
    uvBox = float4(minx * p00, -maxy * p11, maxx * p00, -miny * p11) * 0.5 + 0.5; float2 pad = 0.5 * float2(g_frame.invRenderW, g_frame.invRenderH); uvBox += float4(-pad, pad); return true; // pad covers the jitter
}
bool occlusionVisible(float3 worldC, float r, float4x4 view, float4x4 clip) {
    float3 c = mul(view, float4(worldC, 1)).xyz; float near = g_frame.cameraPos.w; float4 box;
    float p00 = length(clip[0].xyz), p11 = length(clip[1].xyz); // rows of P*V: |row| recovers the focal lengths (the jitter term is negligible here)
    if (!projectSphere(c, r, near, p00, p11, box)) return true;
    Texture2D<float> hzb = ResourceDescriptorHeap[g.hzb]; float2 size = (box.zw - box.xy) * float2(g_frame.hzbW, g_frame.hzbH); uint mip = min(uint(ceil(log2(max(max(size.x, size.y), 1)))), g_frame.hzbMips - 1);
    int2 dim = max(int2(g_frame.hzbW, g_frame.hzbH) >> mip, 1), lo = clamp(int2(box.xy * dim - 0.01), 0, dim - 1), hi = clamp(int2(box.zw * dim + 0.01), 0, dim - 1); hi = min(hi, lo + 2);
    float d = 1; for (int y = lo.y; y <= hi.y; y++) for (int x = lo.x; x <= hi.x; x++) d = min(d, hzb.Load(int3(x, y, mip)));
    return near / (-c.z - r) >= d;
}
[numthreads(1, 1, 1)] void reset() {
    RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args];
    for (uint i = 0; i < 128; i += 16) { c.Store4(i, 0); } for (uint j = 0; j < 7; j++) a.Store3(j * 12, uint3(0, 1, 1));
}
[numthreads(64, 1, 1)] void instances(uint id : SV_DispatchThreadID) {
    if (id >= g_frame.instanceCount) return;
    Instance inst = loadInstance(id); if (!(inst.flags & INST_VISIBLE)) return;
    Mesh m = loadMesh(inst.mesh); float3 c = mulPoint(inst.world, m.sphere.xyz); float r = m.sphere.w * inst.maxScale;
    if (!frustumVisible(c, r)) return;
    RWByteAddressBuffer counters = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> chunks = ResourceDescriptorHeap[g.chunks];
    uint n = (m.meshletCount + MESHLET_CHUNK - 1) / MESHLET_CHUNK, at; counters.InterlockedAdd(C_CHUNKS, n, at);
    for (uint i = 0; i < n && at + i < MAX_CHUNKS; i++) chunks[at + i] = uint2(id, i * MESHLET_CHUNK);
}
[numthreads(1, 1, 1)] void prepareMeshlets() {
    RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args];
    if (g.phase == 0) a.Store(0, min(min(c.Load(C_CHUNKS), MAX_CHUNKS), 65535)); else a.Store(12, (min(c.Load(C_OCCLUDED), MAX_VISIBLE_MESHLETS) + 63) / 64);
}
void emit(uint instance, uint meshlet, bool masked, bool glass) {
    RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> v = ResourceDescriptorHeap[g.visible]; uint at;
    if (glass) { c.InterlockedAdd(C_GLASS, 1, at); if (at < MAX_VISIBLE_MESHLETS - GLASS_BASE) v[GLASS_BASE + at] = uint2(instance, meshlet); return; }
    if (masked) { c.InterlockedAdd(C_MASKED, 1, at); if (at < GLASS_BASE - MASKED_BASE) v[MASKED_BASE + at] = uint2(instance, meshlet); }
    else { c.InterlockedAdd(C_OPAQUE, 1, at); if (at < MASKED_BASE) v[at] = uint2(instance, meshlet); }
}
void processMeshlet(uint instanceId, uint meshletId, bool first) {
    Instance inst = loadInstance(instanceId); Mesh m = loadMesh(inst.mesh); if (meshletId >= m.meshletCount) return;
    ByteAddressBuffer b = ResourceDescriptorHeap[NonUniformResourceIndex(m.buffer)]; Meshlet k = b.Load<Meshlet>(m.meshletOffset + meshletId * 32);
    Geometry geo = loadGeometry(m.geometryOffset + (k.counts >> 16)); Material mat = loadMaterial(materialIndex(inst, geo)); bool masked = (mat.flags & (MAT_ALPHA_MASK | MAT_ALPHA_BLEND | MAT_DOUBLE_SIDED | MAT_TRANSMISSIVE)) != 0;
    bool skinned = (inst.flags & INST_SKINNED) != 0; float4 sph = skinned ? m.sphere : k.sphere;
    float3 c = mulPoint(inst.world, sph.xyz); float r = sph.w * inst.maxScale;
    if (first) {
        if (!frustumVisible(c, r)) return;
        if (!masked && !skinned) { // back facing cluster cone; only valid for (nearly) uniform scale
            float3 s = float3(dot(inst.world[0].xyz, inst.world[0].xyz), dot(inst.world[1].xyz, inst.world[1].xyz), dot(inst.world[2].xyz, inst.world[2].xyz));
            if (max3(s) < 1.02 * min(s.x, min(s.y, s.z))) { int4 q = int4(k.cone << 24, k.cone << 16, k.cone << 8, k.cone) >> 24; float3 axis = normalize(mulVector(inst.world, q.xyz / 127.0)), d = c - g_frame.cameraPos.xyz; if (dot(d, axis) >= q.w / 127.0 * length(d) + r) return; }
        }
        if (g_frame.historyValid) {
            float3 pc = mulPoint(inst.prevWorld, sph.xyz);
            if (!occlusionVisible(pc, r, g_frame.prevView, g_frame.prevWorldToClip)) { RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; RWStructuredBuffer<uint2> o = ResourceDescriptorHeap[g.occluded]; uint at; cn.InterlockedAdd(C_OCCLUDED, 1, at); if (at < MAX_VISIBLE_MESHLETS) o[at] = uint2(instanceId, meshletId); return; }
        }
    } else if (!occlusionVisible(c, r, g_frame.view, g_frame.worldToClip)) return;
    emit(instanceId, meshletId, masked, ((mat.flags & (MAT_TRANSMISSIVE | MAT_VEIL)) && (g_frame.flags & FRAME_FLAG_FAST)) || ((g_frame.flags & FRAME_FLAG_PANES) && ((mat.flags & MAT_VEIL) || ((mat.flags & MAT_TRANSMISSIVE) && (inst.flags & INST_PANE)))));
}
[numthreads(64, 1, 1)] void meshlets(uint i : SV_GroupIndex, uint3 gid : SV_GroupID) { RWStructuredBuffer<uint2> chunks = ResourceDescriptorHeap[g.chunks]; uint2 c = chunks[gid.x]; processMeshlet(c.x, c.y + i, true); }
[numthreads(64, 1, 1)] void meshletsLate(uint id : SV_DispatchThreadID) { RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; if (id >= min(cn.Load(C_OCCLUDED), MAX_VISIBLE_MESHLETS)) return; RWStructuredBuffer<uint2> o = ResourceDescriptorHeap[g.occluded]; processMeshlet(o[id].x, o[id].y, false); }

[numthreads(1, 1, 1)] void prepareDraws() {
    RWByteAddressBuffer c = ResourceDescriptorHeap[g.counters], a = ResourceDescriptorHeap[g.args]; uint2 total = uint2(min(c.Load(C_OPAQUE), MASKED_BASE), min(c.Load(C_MASKED), GLASS_BASE - MASKED_BASE)), first = 0;
    if (g.phase == 1) first = c.Load2(C_COUNT); // phase 2 continues after phase 1
    uint2 n = total - first; c.Store2(C_FIRST + g.phase * 8, first + uint2(0, MASKED_BASE)); c.Store2(C_COUNT + g.phase * 8, n);
    for (uint i = 0; i < 2; i++) a.Store3(24 + (g.phase * 2 + i) * 12, uint3(min(n[i], 65535), (n[i] + 65534) / 65535, 1));
    const uint clear = min(c.Load(C_GLASS), MAX_VISIBLE_MESHLETS - GLASS_BASE); c.Store(C_FIRST + 16, GLASS_BASE); c.Store(C_COUNT + 16, clear); a.Store3(72, uint3(min(clear, 65535), (clear + 65534) / 65535, 1));
}
