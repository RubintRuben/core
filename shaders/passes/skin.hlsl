// Linear blend skinning into per instance vertex buffers. Layout of the target: positions, previous positions, attributes.
#include "include/common.hlsl"
struct Push { uint source, positionOffset, attribOffset, skinOffset, target, vertexCount, bones, boneOffset; uint copyPrevious; };
ConstantBuffer<Push> g : register(b0);
[numthreads(64, 1, 1)] void main(uint i : SV_DispatchThreadID) {
    if (i >= g.vertexCount) return; ByteAddressBuffer s = ResourceDescriptorHeap[g.source]; RWByteAddressBuffer o = ResourceDescriptorHeap[g.target]; StructuredBuffer<float4> bones = ResourceDescriptorHeap[g.bones];
    float3 p = asfloat(s.Load3(g.positionOffset + i * 12)); uint4 a = s.Load4(g.attribOffset + i * 16); uint2 sk = s.Load2(g.skinOffset + i * 8); float4 m[3] = {(float4)0, (float4)0, (float4)0}; float total = 0;
    for (uint k = 0; k < 4; k++) { float w = ((sk.y >> (k * 8)) & 0xFF) / 255.0; uint b = g.boneOffset + ((sk.x >> (k * 8)) & 0xFF) * 3; for (uint r = 0; r < 3; r++) m[r] += bones[b + r] * w; total += w; }
    if (total <= 0) { m[0] = float4(1, 0, 0, 0); m[1] = float4(0, 1, 0, 0); m[2] = float4(0, 0, 1, 0); } else for (uint r = 0; r < 3; r++) m[r] /= total;
    uint prev = g.vertexCount * 12; if (g.copyPrevious) o.Store3(prev + i * 12, o.Load3(i * 12)); float3 np = mulPoint(m, p); o.Store3(i * 12, asuint(np)); if (!g.copyPrevious) o.Store3(prev + i * 12, asuint(np));
    float3 n = mulNormal(m, octDecode(unpackSnorm16x2(a.x))), t = safeNormalize(mulVector(m, octDecode(unpackSnorm16x2(a.y)))); a.x = packSnorm16x2(octEncode(n)); a.y = (packSnorm16x2(octEncode(t)) & ~1u) | (a.y & 1); o.Store4(g.vertexCount * 24 + i * 16, a);
}
