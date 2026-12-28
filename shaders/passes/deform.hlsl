// Runs the vertex function of project shaders over a mesh, into the same per instance buffers that skinning uses: positions, previous positions, attributes.
#include "include/material.hlsl"
struct Push { uint source, positionOffset, attribOffset, target, vertexCount, copyPrevious; uint indexOffset, indexCount, material, instance, first, simple; };
ConstantBuffer<Push> g : register(b0);
[numthreads(64, 1, 1)] void copy(uint i : SV_DispatchThreadID) { // last frame's result becomes the previous position, the rest starts from the undeformed mesh
    i += g.first; if (i >= g.vertexCount) return; ByteAddressBuffer s = ResourceDescriptorHeap[g.source]; RWByteAddressBuffer o = ResourceDescriptorHeap[g.target]; uint3 p = s.Load3(g.positionOffset + i * 12);
    o.Store3((g.vertexCount + i) * 12, g.copyPrevious ? o.Load3(i * 12) : p); o.Store3(i * 12, p); o.Store4(g.vertexCount * 24 + i * 16, s.Load4(g.attribOffset + i * 16));
}
#if CORE_CUSTOM
[numthreads(64, 1, 1)] void main(uint i : SV_DispatchThreadID) { // over the vertices of one submesh, or over its indices where others share them: writing a vertex twice does no harm
    if (i >= g.indexCount) return; ByteAddressBuffer s = ResourceDescriptorHeap[g.source]; RWByteAddressBuffer o = ResourceDescriptorHeap[g.target]; Instance inst = loadInstance(g.instance); uint k = g.indexOffset == 0xFFFFFFFF ? g.first + i : s.Load(g.indexOffset + i * 4), id = customId(loadMaterial(g.material).flags);
    uint4 a = s.Load4(g.attribOffset + k * 16); float3 n = octDecode(unpackSnorm16x2(a.x)), t, b, p[3]; basis(n, t, b); float3 base = asfloat(s.Load3(g.positionOffset + k * 12)); const float e = 0.01 / max(inst.maxScale, 1e-4);
    const bool own = g.indexOffset == 0xFFFFFFFF; if (own) o.Store3((g.vertexCount + k) * 12, g.copyPrevious ? o.Load3(k * 12) : asuint(base));
    float3 at[3] = {base, base + t * e, base + b * e}; Vertex v; p[1] = p[2] = 0; for (uint q = 0; q < (g.simple ? 1 : 3); q++) { v.position = at[q]; v.normal = n; v.worldPosition = mulPoint(inst.world, at[q]); v.uv = asfloat(a.zw); v.time = g_frame.prevCameraPos.w; v.index = k; customVertex(id, v, g.material); p[q] = v.position; }
    float3 m = g.simple ? n : cross(p[1] - p[0], p[2] - p[0]); m = dot(m, m) > 0 ? normalize(m) : n; a.x = packSnorm16x2(octEncode(m)); o.Store3(k * 12, asuint(p[0])); o.Store4(g.vertexCount * 24 + k * 16, a);
}
#else
[numthreads(1, 1, 1)] void main() {}
#endif
