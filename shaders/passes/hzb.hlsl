// Depth pyramid holding the farthest depth (minimum, reverse Z).
#include "include/common.hlsl"
struct Push { uint src, dst, srcW, srcH, dstW, dstH, fromDepth, pad; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    if (px.x >= g.dstW || px.y >= g.dstH) return;
    RWTexture2D<float> o = ResourceDescriptorHeap[g.dst]; uint2 src = uint2(g.srcW, g.srcH), dst = uint2(g.dstW, g.dstH), lo = px * src / dst, hi = min((((px + 1) * src + dst - 1) / dst), src); float d = 1;
    if (g.fromDepth) { Texture2D<float> t = ResourceDescriptorHeap[g.src]; for (uint y = lo.y; y < hi.y; y++) for (uint x = lo.x; x < hi.x; x++) d = min(d, t[uint2(x, y)]); }
    else { RWTexture2D<float> t = ResourceDescriptorHeap[g.src]; for (uint y = lo.y; y < hi.y; y++) for (uint x = lo.x; x < hi.x; x++) d = min(d, t[uint2(x, y)]); }
    o[px] = d;
}
