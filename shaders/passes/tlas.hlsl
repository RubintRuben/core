// Writes D3D12_RAYTRACING_INSTANCE_DESC records straight from the GPU scene, so the CPU never touches per instance RT data.
#include "include/common.hlsl"
struct Push { uint output; };
ConstantBuffer<Push> g : register(b0);
[numthreads(64, 1, 1)] void main(uint i : SV_DispatchThreadID) {
    if (i >= g_frame.instanceCount) return; RWByteAddressBuffer o = ResourceDescriptorHeap[g.output]; Instance s = loadInstance(i); Mesh m = loadMesh(s.mesh); const uint mask = (s.flags & INST_HELD ? s.rayMask & ~RAYMASK_SCATTER : s.rayMask) | ((s.flags & INST_SELECTED) ? RAYMASK_SELECTED : 0) | ((s.rayMask & RAYMASK_SCATTER) && !(s.flags & (INST_HELD | INST_LIVE)) ? RAYMASK_STILL : 0); const bool far = (mask & RAYMASK_FINE) && distance(float3(s.world[0].w, s.world[1].w, s.world[2].w), g_frame.cameraPos.xyz) > 30 + 25 * frac(i * 0.61803398875); /* too small to see a shadow. They end one after the other, without a line */ const bool on = mask != 0 && !far && (m.blasLo | m.blasHi) != 0;
    o.Store4(i * 64, asuint(s.world[0])); o.Store4(i * 64 + 16, asuint(s.world[1])); o.Store4(i * 64 + 32, asuint(s.world[2]));
    // flags: FORCE_NON_OPAQUE = 8, TRIANGLE_CULL_DISABLE = 1
    o.Store4(i * 64 + 48, uint4(i | ((on ? mask : 0) << 24), (1u | ((s.flags & INST_FORCE_ALPHA) ? 8u : 0u)) << 24, on ? m.blasLo : 0, on ? m.blasHi : 0));
}
