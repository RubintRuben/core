// Temporal anti-aliasing and upscaling for GPUs without DLSS (or when it is switched off).
#include "include/common.hlsl"
struct Push { uint color, motion, depth, history, output, reset, mask, pad1; };
ConstantBuffer<Push> g : register(b0);
float3 tm(float3 c) { return c / (1 + luminance(c)); } float3 itm(float3 c) { return c / max(1 - luminance(c), 1e-4); }
float3 ycc(float3 c) { return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25))); }
float3 rgb(float3 c) { return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    float2 dsz = float2(g_frame.displayW, g_frame.displayH), rsz = float2(g_frame.renderW, g_frame.renderH); if (any(px >= uint2(dsz))) return;
    Texture2D<float4> cT = ResourceDescriptorHeap[g.color], hT = ResourceDescriptorHeap[g.history]; Texture2D<float2> mT = ResourceDescriptorHeap[g.motion]; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.output];
    float2 uv = (px + 0.5) / dsz, rp = uv * rsz + float2(g_frame.jitterX, g_frame.jitterY); int2 c = int2(floor(rp)), closest = c; float best = 0; float3 m1 = 0, m2 = 0, sum = 0; float ws = 0, wm = 0, scale = rsz.x / dsz.x;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { int2 q = clamp(c + int2(x, y), 0, int2(rsz) - 1); float3 s = ycc(tm(cT[q].rgb)); m1 += s; m2 += s * s; float2 d = (float2(q) + 0.5 - rp) / max(scale, 0.5); float w = exp(-1.8 * dot(d, d) * 1.2); sum += s * w; ws += w; wm = max(wm, w); float z = dT[q]; float inv = z > 0 ? 1 / z : 0; if (inv > best) { best = inv; closest = q; } }
    m1 /= 9; float3 dev = sqrt(max(m2 / 9 - m1 * m1, 0)); float3 cur = sum / ws; float2 mv = mT[closest] / rsz, huv = uv + mv; float3 res = cur;
    if (!g.reset && all(huv > 0) && all(huv < 1)) { float3 h = ycc(tm(finite3(catmullRom(hT, huv, dsz)))); float speed = length(mv * dsz); float3 k = dev * lerp(1.6, 1.0, saturate(speed * 0.1)); h = clamp(h, m1 - k, m1 + k); float fresh = 0; if (g.mask != NO_INDEX) { Texture2D<float> k2 = ResourceDescriptorHeap[g.mask]; fresh = k2.SampleLevel(s_clamp, uv, 0); } res = lerp(h, cur, clamp(0.1 * wm + 0.01 * speed + 0.25 * fresh, 0.03, 0.35)); } // particles have no motion vectors
    o[px] = float4(finite3(itm(max(rgb(res), 0))), 1);
}
