// The shadow of the sun, apart from all other light: it has to be sharp where a blade of grass touches the ground, soft under a crown, and must not lag behind when something moves.
// One ray per pixel (or the shadow maps, passes/fast.hlsl) gives: x = how much of the sun arrives, y = metres to what hides it, -1 = turned away from the sun. The distance tells how wide the real
// penumbra is at every place, and only that far the noise is averaged. Within a pixel's width nothing is filtered at all. passes/compose.hlsl lights the surface with the result.
#include "include/light.hlsl"
#include "include/rt.hlsl"
struct Push { uint depth, normal, material, motion, prevDepth, prevNormal, input, tiles, history, output, step, pad; };
ConstantBuffer<Push> g : register(b0);
#define WIDEST 28.0 // pixels
float ign(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }
float penumbra(float dist, float depth) { return min(dist * g_frame.sunColor.w / (depth * g_frame.pixelSpread), WIDEST); } // radius in pixels

[numthreads(8, 8, 1)] void trace(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.output]; const float depth = dT[px]; if (depth <= 0 || !sunEnabled()) { o[px] = float2(depth <= 0 ? 1 : 0, -1); return; }
    Texture2D<float4> nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float3 n = octDecode(nT[px].zw), p = worldFromDepth(px, depth); const float4 m = mT[px]; float ior, leaf; unpackIor(m.w, m.y, ior, leaf);
    const float2 q = float2(px) + 5.588238 * float(g_frame.frameIndex & 63); const float3 l = sunDirectionSample(frac(float2(ign(px), ign(float2(px.yx) + 47.7)) + float(g_frame.frameIndex & 1023) * float2(0.75487766625, 0.56984029100))); /* each number goes its own way from frame to frame, or a pixel would only see a line across the sun: soft edges with teeth */ const float side = dot(n, l); if (side <= 0 && leaf <= 0) { o[px] = float2(0, -1); return; }
    const float3 from = offsetRay(p, side > 0 ? n : -n); if (!validRay(from, l)) { o[px] = float2(0, -1); return; } RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_frame.tlas]; RayDesc r; r.Origin = from; r.Direction = l; r.TMin = 0; r.TMax = FLT_BIG; const float rnd = ign(q + 21.3);
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> k; k.TraceRayInline(tlas, RAY_FLAG_NONE, RAYMASK_SHADOW | RAYMASK_FINE, r);
    g_veiled = true; for (uint c = 0; c < RAY_CANDIDATE_LIMIT && k.Proceed(); c++) if (candidateIsSolid(k.CandidateInstanceID(), k.CandidateGeometryIndex(), k.CandidatePrimitiveIndex(), k.CandidateTriangleBarycentrics(), rnd, true, from + l * k.CandidateTriangleRayT())) k.CommitNonOpaqueTriangleHit();
    o[px] = k.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? float2(0, min(k.CommittedRayT(), 1000)) : float2(g_veil, 0);
}

// For every 8x8 pixels: x = the widest penumbra, y = 1 all lit, 0 all dark, 0.5 both. Most of the picture is one or the other and needs no filter
[numthreads(8, 8, 1)] void tiles(uint2 id : SV_DispatchThreadID) {
    const uint2 size = uint2(g_frame.renderW, g_frame.renderH); if (any(id * 8 >= size)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; Texture2D<float2> iT = ResourceDescriptorHeap[g.input]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.output]; float wide = 0, lit = 0, dark = 0;
    for (uint y = 0; y < 8; y++) for (uint x = 0; x < 8; x++) { const uint2 p = id * 8 + uint2(x, y); if (any(p >= size)) continue; const float2 s = iT[p]; if (s.y < 0) continue; if (s.x > 0) lit = 1; if (s.x < 1) { dark = 1; wide = max(wide, penumbra(s.y, dT[p])); } }
    o[id] = float2(wide, lit > 0 && dark > 0 ? 0.5 : lit > 0 ? 1 : 0);
}

// step 0: how far away is what hides the sun, then the mean within the penumbra. step 1: once more with other places. Output x = light, y = radius of the penumbra in pixels
[numthreads(8, 8, 1)] void blur(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(int2(px) >= size)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; Texture2D<float2> iT = ResourceDescriptorHeap[g.input], tT = ResourceDescriptorHeap[g.tiles]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.output];
    const float2 c = iT[px]; const float depth = dT[px]; if (depth <= 0 || c.y < 0) { o[px] = float2(c.x, g.step == 0 ? -1 : c.y); return; }
    float wide = 0; bool lit = false, dark = false; { const int2 t = int2(px) / 8, last = (size - 1) / 8; for (int y = -3; y <= 3; y += 1) for (int x = -3; x <= 3; x += 1) { if (max(abs(x), abs(y)) > 1 && ((x ^ y) & 1)) continue; const float2 v = tT[clamp(t + int2(x, y), 0, last)]; if (max(abs(x), abs(y)) * 8 - 7 > v.x) continue; wide = max(wide, v.x); lit = lit || v.y > 0; dark = dark || v.y < 1; } }
    if (!lit || !dark || wide < 0.6) { o[px] = float2(c.x, 0); return; }
    Texture2D<float4> nT = ResourceDescriptorHeap[g.normal]; const float3 G = octDecode(nT[px].zw), r0 = primaryRay(pixelUv(px)); const float gc = dot(r0, G), gx = dot(primaryRay(pixelUv(px + uint2(1, 0))) - r0, G), gy = dot(primaryRay(pixelUv(px + uint2(0, 1))) - r0, G), plane = gc * depth;
    const float turn = ign(float2(px) + 5.588238 * float(g_frame.frameIndex & 63) + g.step * 33.3) * 2 * PI; float radius = c.y;
    if (g.step == 0) { // the mean distance of what hides the sun around here
        const float w0 = max(penumbra(c.y, depth), 0.5); float sum = c.x < 1 && c.y > 0 ? 1 / w0 : 0, n = c.x < 1 && c.y > 0 ? 1 / sq(w0) : 0; /* the closest thing decides: behind the edge of a window the crown of a tree must not blur the edge */ for (uint i = 0; i < 8; i++) { const float rr = 1 + (i + 0.5) / 8 * max(wide - 1, 0), a = i * 2.39996323 + turn; const float2 f = float2(cos(a), sin(a)) * rr; const int2 q = int2(px) + int2(round(f)); if (any(q < 0) || any(q >= size)) continue; const float z = dT[q]; const float2 s = iT[q]; if (z <= 0 || s.y <= 0 || s.x >= 1) continue;
            const float2 e = float2(q - int2(px)); if (abs((gc + gx * e.x + gy * e.y) * z - plane) > 0.01 * depth + 0.02) continue; const float w = penumbra(s.y, depth), k = saturate(w + 2 - length(e)); /* does its shadow reach as far as here? */ const float w1 = max(w, 0.5); sum += k / w1; n += k / sq(w1); }
        radius = n < 1e-5 ? 0.3 : sum / n;
    }
    if (radius < 0.25) { o[px] = float2(c.x, radius); return; }
    float sum = c.x, n = 1; const uint N = g.step == 0 ? 8 : 6; const float reach = max(radius * (g.step == 0 ? 0.55 : 0.3), 1.2); /* the rays have spread it already: a wide filter would make it wider still */
    for (uint j = 0; j < N; j++) {
        const float rr = sqrt((j + 0.5) / N) * reach, a = j * 2.39996323 + turn + 1.3; const int2 q = int2(px) + int2(round(float2(cos(a), sin(a)) * rr)); if (any(q < 0) || any(q >= size)) continue; const float z = dT[q]; const float2 s = iT[q]; if (z <= 0 || s.y < 0) continue;
        const float2 e = float2(q - int2(px)); const float off = abs((gc + gx * e.x + gy * e.y) * z - plane) / (0.004 * depth + 0.01); float w = exp(-off * off); if (g.step == 0) { if (s.x < 1 && s.y > 0) w *= saturate(penumbra(s.y, depth) + 1.5 - length(e)); /* a blade of grass close by must not darken its surroundings */ } else w *= saturate(1.5 - abs(s.y - radius) / (radius + 1)) * saturate(radius + 1.5 - length(e)); sum += s.x * w; n += w;
    }
    o[px] = float2(sum / n, radius);
}

// A few frames together, only where there is a penumbra. What was there before has to lie within what the surroundings show now: a shadow that moves on leaves nothing behind
[numthreads(8, 8, 1)] void steady(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(int2(px) >= size)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth], pD = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float2> iT = ResourceDescriptorHeap[g.input], hT = ResourceDescriptorHeap[g.history], mv = ResourceDescriptorHeap[g.motion]; RWTexture2D<float2> o = ResourceDescriptorHeap[g.output];
    const float2 c = iT[px]; const float depth = dT[px]; if (depth <= 0 || c.y < 0.25 || !g_frame.historyValid) { o[px] = float2(c.x, 1); return; }
    float m1 = 0, m2 = 0, n = 0; for (int y = -2; y <= 2; y += 1) for (int x = -2; x <= 2; x += 1) { if ((x ^ y) & 1) continue; const int2 q = clamp(int2(px) + int2(x, y), 0, size - 1); const float2 s = iT[q]; if (s.y < 0 || abs(dT[q] - depth) > 0.03 * depth) continue; m1 += s.x; m2 += s.x * s.x; n++; } m1 /= max(n, 1); m2 = sqrt(max(m2 / max(n, 1) - m1 * m1, 0));
    const float expected = lastDepth(px, worldFromDepth(px, depth)); const float2 q = float2(px) + mv[px]; const int2 b = int2(floor(q)); const float2 f = q - b; float2 h = 0; float w = 0;
    for (int i = 0; i < 4; i++) { const int2 k = int2(i & 1, i >> 1), t = b + k; if (any(t < 0) || any(t >= size)) continue; const float v = (k.x ? f.x : 1 - f.x) * (k.y ? f.y : 1 - f.y); if (abs(pD[t] - expected) > 0.03 * expected + 0.02) continue; h += hT[t] * v; w += v; }
    if (w < 0.1) { o[px] = float2(c.x, 1); return; } h /= w; const float room = 1.5 * m2 + 0.04; const float old = clamp(h.x, m1 - room, m1 + room), kept = abs(old - h.x) > 0.1 ? min(h.y, 4) : h.y, count = min(kept + 1, lerp(2, 16, saturate((c.y - 0.25) / 3))); o[px] = float2(lerp(old, c.x, 1 / count), count);
}
