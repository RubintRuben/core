// Outline of what is selected in the editor. Rays through the centres of the display pixels find its whole shape, also behind other things: the picture
// itself is jittered and has a lower resolution (the line would flicker), and every blade of grass in front of the object would cut an edge into it.
#include "include/light.hlsl"
struct Push { uint a, b, radius, down, shrink; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void shape(uint2 px : SV_DispatchThreadID) { // b = mask: 1 = selected, 0.5 = selected and hidden
    if (px.x >= g_frame.displayW || px.y >= g_frame.displayH) return; RWTexture2D<float> o = ResourceDescriptorHeap[g.b];
    const float3 d = normalize(primaryRay((px + 0.5) / float2(g_frame.displayW, g_frame.displayH))); float3 p = g_frame.cameraPos.xyz; float left = FLT_BIG, v = 0;
    for (uint i = 0; i < 4; i++) { // first the object itself, then what stands in front of it; grass and leaves do not count
        const Hit h = traceClosest(p, d, left, 0.5, i ? RAYMASK_VISIBLE : RAYMASK_SELECTED); if (i == 0) { if (!h.valid) break; v = 1; left = h.t * 0.997 - 0.02; } else if (!h.valid) break;
        else { if (!loadGeometry(loadMesh(loadInstance(h.instance).mesh).rayGeometryOffset + h.geometry).loose) { v = 0.5; break; } p += d * (h.t + 0.005); left -= h.t + 0.005; } if (left <= 0) break;
    }
    o[px] = v;
}
[numthreads(8, 8, 1)] void close(uint2 px : SV_DispatchThreadID) { // a = mask, b = result, one axis: first the largest value around, then the smallest. Fills narrow gaps, so that a tuft of grass gets one line instead of one per blade
    const int2 hi = int2(g_frame.displayW, g_frame.displayH) - 1; if (any(int2(px) > hi)) return; Texture2D<float> t = ResourceDescriptorHeap[g.a]; RWTexture2D<float> o = ResourceDescriptorHeap[g.b];
    float v = t[px]; const int2 d = g.down ? int2(0, 1) : int2(1, 0); for (int i = 1; i <= int(g.radius); i++) { const float a = t[clamp(int2(px) + d * i, 0, hi)], b = t[clamp(int2(px) - d * i, 0, hi)]; v = g.shrink ? min(v, min(a, b)) : max(v, max(a, b)); } o[px] = v;
}
