// Inline ray tracing helpers. Alpha tested, blended and glass geometry is non-opaque and resolved in the candidate loop.
#ifndef CORE_RT_HLSL
#define CORE_RT_HLSL
#include "include/brdf.hlsl"

// Call traceShadow and traceClosest from as few places as possible (use loops): every call site inlines a full copy of the traversal and
// the shading behind it. passes/lighting.hlsl once had 23 copies (28000 lines of DXIL) and hung the GPU at random (DEVICE_HUNG, RTX 2060
// SUPER, driver 610.88). With 4 copies (7900 lines) it ran clean, also without the two safety nets below, which only hid the problem.
#define RAY_CANDIDATE_LIMIT 256
bool validRay(float3 o, float3 d) { return isFinite3(o) && isFinite3(d) && max3(abs(o)) < 1e7 && abs(dot(d, d) - 1) < 0.1; } // a NaN or endless ray can hang the hardware traversal
struct Hit { float t; uint instance, geometry, prim; float2 bary; bool valid; };
// Shadow rays of the picture itself do not throw dice at a pane that is half there: they go on and remember how much of the light is left. A pattern of dots on the ground would crawl with every step
static bool g_veiled = false; static float g_veil = 1;
bool candidateIsSolid(uint instanceId, uint geometryIndex, uint prim, float2 bary, float rnd, bool shadow, float3 position) {
    Instance inst = loadInstance(instanceId); Geometry g = loadGeometry(loadMesh(inst.mesh).rayGeometryOffset + geometryIndex); const uint mi = materialIndex(inst, g); Material m = loadMaterial(mi);
    if ((m.flags & MAT_TRANSMISSIVE) && shadow) return false;
    if (!(m.flags & (MAT_ALPHA_MASK | MAT_ALPHA_BLEND))) return true;
    float a = m.baseColor.a;
    if (m.texBase != NO_INDEX || (m.flags & MAT_CUSTOM_ALPHA)) {
        uint3 i = loadIndices(g, prim); VertexAttrib a0 = loadAttrib(g, i.x), a1 = loadAttrib(g, i.y), a2 = loadAttrib(g, i.z);
        float2 uv = materialUv(m, float2(a0.u, a0.v) * (1 - bary.x - bary.y) + float2(a1.u, a1.v) * bary.x + float2(a2.u, a2.v) * bary.y);
        if (m.texBase != NO_INDEX) { Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(m.texBase)]; a *= t.SampleLevel(s_wrap, uv, 1).a; }
#if CORE_CUSTOM
        if (m.flags & MAT_CUSTOM_ALPHA) { SurfaceInput s = (SurfaceInput)0; s.uv = uv; s.position = position; s.time = g_frame.prevCameraPos.w; s.uvSize = 1.0 / 512; s.pixelSize = 0.01; s.material = mi; s.entity = inst.entity; a = customAlpha(customId(m.flags), a, s); }
#endif
    }
    if (shadow && g_veiled && !(m.flags & MAT_ALPHA_MASK)) { g_veil *= 1 - saturate(a); return g_veil < 0.01; }
    return a >= ((m.flags & MAT_ALPHA_MASK) ? m.alphaCutoff : max(rnd, 1e-3));
}
bool traceShadow(float3 origin, float3 dir, float tMax, float rnd, uint mask = RAYMASK_SHADOW) { // true = blocked
    g_veil = 1; if (!validRay(origin, dir)) return true;
    RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_frame.tlas];
    RayDesc r; r.Origin = origin; r.Direction = dir; r.TMin = 0; r.TMax = tMax;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q; q.TraceRayInline(tlas, RAY_FLAG_NONE, mask, r);
    for (uint c = 0; c < RAY_CANDIDATE_LIMIT && q.Proceed(); c++) if (candidateIsSolid(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), rnd, true, origin + dir * q.CandidateTriangleRayT())) q.CommitNonOpaqueTriangleHit();
    return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}
bool traceRoof(float3 p) { // is there anything solid above? Leaves do not count: a ray up along a tree would have to look at hundreds of them
    if (!all(abs(p) < 1e6)) return false; RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_frame.tlas]; RayDesc r; r.Origin = p; r.Direction = normalize(float3(0.02, 1, 0.01)); r.TMin = 0; r.TMax = 60;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q; q.TraceRayInline(tlas, RAY_FLAG_NONE, RAYMASK_SHADOW, r); q.Proceed(); return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}
// Every kind of ray through one copy of the traversal: for shaders that need several kinds, called from a [loop]. flags: RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, RAY_FLAG_CULL_NON_OPAQUE
Hit traceAny(float3 origin, float3 dir, float tMax, float rnd, uint mask, uint flags, bool shadow) {
    Hit h; h.valid = false; h.t = tMax; h.instance = h.geometry = h.prim = 0; h.bary = 0; if (!validRay(origin, dir)) return h; RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_frame.tlas]; RayDesc r; r.Origin = origin; r.Direction = dir; r.TMin = 0; r.TMax = tMax;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q; q.TraceRayInline(tlas, flags, mask, r);
    for (uint c = 0; c < RAY_CANDIDATE_LIMIT && q.Proceed(); c++) if (candidateIsSolid(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), rnd, shadow, origin + dir * q.CandidateTriangleRayT())) q.CommitNonOpaqueTriangleHit();
    h.valid = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT; if (h.valid) { h.t = q.CommittedRayT(); h.instance = q.CommittedInstanceID(); h.geometry = q.CommittedGeometryIndex(); h.prim = q.CommittedPrimitiveIndex(); h.bary = q.CommittedTriangleBarycentrics(); } return h;
}
Hit traceClosest(float3 origin, float3 dir, float tMax, float rnd, uint mask = RAYMASK_VISIBLE, float clear = 0) { // clear: leaves and other cut out things that are closer than this do not count
    if (!validRay(origin, dir)) { Hit none; none.valid = false; none.t = tMax; none.instance = none.geometry = none.prim = 0; none.bary = 0; return none; }
    RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_frame.tlas];
    RayDesc r; r.Origin = origin; r.Direction = dir; r.TMin = 0; r.TMax = tMax;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q; q.TraceRayInline(tlas, RAY_FLAG_NONE, mask, r);
    for (uint c = 0; c < RAY_CANDIDATE_LIMIT && q.Proceed(); c++) if (q.CandidateTriangleRayT() >= clear && candidateIsSolid(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), rnd, false, origin + dir * q.CandidateTriangleRayT())) q.CommitNonOpaqueTriangleHit();
    Hit h; h.valid = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT; h.t = tMax; h.instance = h.geometry = h.prim = 0; h.bary = 0;
    if (h.valid) { h.t = q.CommittedRayT(); h.instance = q.CommittedInstanceID(); h.geometry = q.CommittedGeometryIndex(); h.prim = q.CommittedPrimitiveIndex(); h.bary = q.CommittedTriangleBarycentrics(); }
    return h;
}
#endif
