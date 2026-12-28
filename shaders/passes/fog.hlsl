// Volumetric fog in a camera aligned grid: sun, lamps and bounced light with ray traced shadows, accumulated over time, then summed up along the view rays.
#include "include/light.hlsl"
#ifdef FAST
#include "include/fast.hlsl"
#else
#include "include/cache.hlsl"
#endif
struct Push { uint scatter, history, result, w, h, d, depth, young; /* pictures since the last cut */ };
ConstantBuffer<Push> g : register(b0);
float3 froxelRay(float2 xy) { return normalize(primaryRay((xy + 0.5) / float2(g.w, g.h))); }
float froxelDistance(float z) { return g_frame.fogRange * sq(z / g.d); }
float4 density(float3 p, float dist, out float3 glow) { // scattering colour * density, density
    float e = dist > g_frame.fogColor.w ? g_frame.fogDensity * exp(-g_frame.fogHeightFalloff * max(p.y, -50)) : 0; float3 c = g_frame.fogColor.rgb * e; glow = 0; StructuredBuffer<FogBox> b = ResourceDescriptorHeap[g_frame.fogBoxes];
    for (uint i = 0; i < g_frame.fogBoxCount; i++) {
        const FogBox v = b[i]; const float3 l = mulPoint(v.toLocal, p); const float r = v.shape.x > 0 ? length(l) * 2 : max3(abs(l)) * 2; if (r >= 1) continue; float a = v.color.w * saturate((1 - r) / max(v.shape.y, 1e-3));
        if (v.shape.z > 0) { float3 q = p / max(v.shape.w, 0.01) + v.wind.xyz * g_frame.prevCameraPos.w; float n = 0, k = 0.5; for (uint o = 0; o < 3; o++) { const float3 f = frac(q), s = f * f * (3 - 2 * f); const int3 c0 = int3(floor(q)); float x = 0; for (uint j = 0; j < 8; j++) { const int3 h = int3(j & 1, (j >> 1) & 1, j >> 2); const uint3 u = uint3(c0 + h); const float3 w = lerp(1 - s, s, float3(h)); x += w.x * w.y * w.z * float(pcg(u.x + pcg(u.y + pcg(u.z))) >> 8) / 16777216.0; } n += x * k; k *= 0.5; q = q * 2.1 + 5.3; } a *= saturate(lerp(1, (n - 0.3) * 3, v.shape.z)); }
        e += a; c += v.color.rgb * a; glow += v.color.rgb * v.wind.w * a;
    } return float4(c, e);
}
float phase(float c) { const float k = g_frame.fogAnisotropy; return (1 - k * k) / (4 * PI * pow(max(1 + k * k - 2 * k * c, 1e-3), 1.5)); }
float3 lampLight(float3 p, float3 dir, inout Rng rng, out float3 l, out float dist) { // the light of one lamp out of six, chosen by how much of it arrives
    l = float3(0, 1, 0); dist = FLT_BIG; if (g_frame.lightCount == 0) return 0; float3 e = 0; float sum = 0, sel = 0;
    for (uint i = 0; i < 6; i++) { LightPick q = pickLight(rng); if (!lightMatters(q.L, p, dir, dir, 0, 0)) continue; pickTriangle(q, rng); const LightSample s = sampleLight(q.L, q.prim, p, float2(rng.white(), rng.white())); const float3 x = s.irradiance * phase(dot(dir, s.dir)); const float y = luminance(x), v = y * q.invPdf / 6; sum += v; if (rng.white() * sum < v) { l = s.dir; dist = s.dist * 0.98; e = x; sel = y; } } return sel > 0 ? e * (sum / sel) : 0;
}
[numthreads(4, 4, 4)] void inject(uint3 id : SV_DispatchThreadID) {
    if (any(id >= uint3(g.w, g.h, g.d))) return; RWTexture3D<float4> o = ResourceDescriptorHeap[g.scatter]; const float3 mid = froxelRay(id.xy); const float da = froxelDistance(id.z), db = froxelDistance(id.z + 1), cosv = dot(mid, -g_frame.view[2].xyz);
    Texture2D<float> hzb = ResourceDescriptorHeap[g_frame.hzb]; const uint mip = min(uint(log2(max(float(g_frame.hzbW) / g.w, 1))) + 1, g_frame.hzbMips - 1); const float far = g_frame.cameraPos.w / max(hzb.SampleLevel(s_clamp, (float2(id.xy) + 0.5) / float2(g.w, g.h), mip), 1e-9);
    if (da * cosv > far * 1.05 + 0.2) { o[id] = 0; return; } // hidden behind a surface: nobody looks at it
    const bool even = g_frame.fogBoxCount == 0; const float3 c = g_frame.cameraPos.xyz + mid * lerp(da, db, 0.5); float3 glow = 0; static const uint turn[4] = {0, 3, 1, 2}; const bool due = (((id.x ^ id.z) & 1) | ((id.y ^ (id.z >> 1)) & 1) << 1) == turn[g_frame.frameIndex & 3] || g.young < 24; /* one cell of four is new in every frame */ float4 m = 0, past = 0; bool known = false, fresh = false; float around = 0; if (even) { m = density(c, distance(c, g_frame.cameraPos.xyz), glow); if (m.w <= 0) { o[id] = 0; return; } }
    if (g.young) { // Colour and density are stored together, and a hidden cell has neither: the quotient is the light of those neighbours that are known. A cell that comes into view starts with the light of the one before it instead of a single noisy ray
        const float4 q = mul(g_frame.prevWorldToClipNoJitter, float4(c, 1)); float3 w = float3(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5, sqrt(saturate(distance(c, g_frame.prevCameraPos.xyz) / g_frame.fogRange)));
        fresh = any(w.xy <= 0) || any(w.xy >= 1); w.xy = saturate(w.xy); /* what just turned into view goes on from the edge of the last picture */ if (q.w > 0 && w.z > 0 && w.z < 1) { Texture3D<float4> h = ResourceDescriptorHeap[g.history]; for (uint n1 = 0; n1 < 4 && !known; n1++) { past = h.SampleLevel(s_clamp, w, 0); known = past.w > 1e-6; w.z -= 1.0 / g.d; if (known && n1 > 0) fresh = true; } if (known && g_frame.lightCount > 0) { float n2 = 0; for (uint i2 = 0; i2 < 6; i2++) { const float s2 = i2 & 1 ? 1 : -1; const float4 v2 = h.SampleLevel(s_clamp, w + (i2 < 2 ? float3(3.5 * s2 / g.w, 0, 0) : i2 < 4 ? float3(0, 3.5 * s2 / g.h, 0) : float3(1.5 * s2 / g.w, 1.5 * s2 / g.h, 1.0 / g.d)), 0); if (v2.w > 1e-6) { around += luminance(v2.rgb) / v2.w; n2++; } } around /= max(n2, 1); } if (known && !even && !due && !fresh) { o[id] = float4(past.rgb * (g_frame.exposure / max(g_frame.prevExposure, 1e-9)), past.w); return; } if (!even) m = density(c, distance(c, g_frame.cameraPos.xyz), glow); if (known) { const float d1 = even ? m.w : max(past.w, m.w * 0.5); past = float4(past.rgb / past.w * d1 * (g_frame.exposure / max(g_frame.prevExposure, 1e-9)), d1); } } }
    if (known && !fresh && !due) { o[id] = past; return; }
    // Only the part of a cell that the camera sees counts. Without that, sunlit fog from outside would shine through the walls of a room as pale spots
    Rng rng = makeRngWhite(id.xy, g_frame.frameIndex, 300 + id.z); Texture2D<float> seen = ResourceDescriptorHeap[g.depth]; float3 dir = mid; float end = db; bool open = false;
    for (uint n0 = 0; n0 < 4 && !open; n0++) { const float2 xy = float2(id.xy) + float2(rng.white(), rng.white()) - 0.5; dir = froxelRay(xy); const float vd = seen[uint2(clamp((xy + 0.5) / float2(g.w, g.h), 0, 0.9999) * float2(g_frame.renderW, g_frame.renderH))], wall = vd > 0 ? vd / max(dot(dir, -g_frame.view[2].xyz), 1e-3) * 0.995 : FLT_BIG; if (wall > da) { open = true; end = min(db, wall); } }
    if (!open) { o[id] = known ? past : 0; return; } const float t = lerp(da, end, rng.white()); const float3 p = g_frame.cameraPos.xyz + dir * t; if (!even) m = density(p, t, glow);
    float3 L = 0, lamp = 0; if (m.w > 0) {
#ifdef FAST
        if (sunEnabled() && sunVisible(p) > 0) L += g_frame.sunColor.rgb * phase(dot(dir, sunDirectionSample(float2(rng.white(), rng.white()))));
        float3 l; float dist; lamp = lampLight(p, dir, rng, l, dist); L += (skyLight(float3(0, 1, 0)) * 0.5 + g_frame.groundColor.rgb * 0.5) * openShare(p);
#else
        // 0 sun, 1 one of the lamps, 2 is there a roof, 3 (one cell of eight after a cut, later one of twenty: their light gathers in the cache) what light comes from somewhere. All of them share one copy of the ray traversal: with a copy for each kind the driver hung now and then and left bright spots in the air
        bool roof = false, asked = false; float3 found = 0; const bool ask = (pcg(id.x + pcg(id.y + pcg(id.z + g_frame.frameIndex))) % (g.young < 48 ? 8 : 20)) == 0;
        [loop] for (uint k = 0; k < 4; k++) {
            float3 l = float3(0, 1, 0), e = 0; float dist = FLT_BIG; uint mask = RAYMASK_SHADOW, flags = RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH;
            if (k == 0) { if (!sunEnabled()) continue; l = sunDirectionSample(float2(rng.white(), rng.white())); e = g_frame.sunColor.rgb * phase(dot(dir, l)); }
            else if (k == 1) { e = lampLight(p, dir, rng, l, dist); if (max3(e) <= 0) continue; }
            else if (k == 2) { l = normalize(float3(0.02, 1, 0.01)); dist = 60; flags |= RAY_FLAG_CULL_NON_OPAQUE; } /* leaves do not count: a ray up along a tree would have to look at hundreds of them */
            else { if (!ask) continue; const float z = rng.white() * 2 - 1, a = rng.white() * 2 * PI; l = float3(sqrt(1 - z * z) * float2(cos(a), sin(a)), z); mask = RAYMASK_SCATTER; flags = RAY_FLAG_NONE; }
            const Hit h = traceAny(p, l, dist, rng.white(), mask, flags, k < 3); if (k < 2) { if (!h.valid) { if (k == 0) L += e; else lamp = e; } continue; } if (k == 2) { roof = h.valid; continue; } asked = true;
            if (!h.valid) found = skyRadiance(l, 3); else { float3 n, a, glow, through; uint f, cell; hitPlace(h.instance, h.geometry, h.prim, l, n, f, through); const float4 c = cacheLookup(p + l * h.t, n, rng, cell); if (!cacheColor(cell, a, glow) || c.w <= 0) { a = 0.3; glow = 0; } found = a * c.rgb + glow; } found = min(found, 4 * luminance(g_frame.groundColor.rgb) + 8 / max(g_frame.exposure, 1e-6));
        }
        // Light from the sky and from everything around. One ray for a cell is noise that stays visible as blotches for a second after every turn; neighbours see almost the same, so all of them put their rays into one value for a wide piece of the air
        const float4 air = cacheAir(p, roof, rng); L += air.rgb; if (asked) { cacheInsertAir(p, roof, found, rng.white()); if (air.w <= 0) L += found * 2; }
#endif
    }
    // A lamp that is picked once in a thousand times counts a thousand times then: such a spark may not outshine what is around. Measured by the average of the neighbours: with the cell's own past as the measure (0.4), dark cells stayed dark
    // and bright ones bright for ever, and stripes and spots grew in the air of every dark room. Sun and air need no limit
    if (known) lamp *= min(1, max(around * (g_frame.exposure / max(g_frame.prevExposure, 1e-9)) * 8, 0.05 / max(m.w, 1e-6)) / max(luminance(lamp) * g_frame.exposure, 1e-9));
    const float4 now = float4(min(finite3(m.rgb * (L + lamp) + glow) * g_frame.exposure, 60000), m.w), old = past; o[id] = known ? lerp(old, now, fresh ? 0.3 : max(1.0 / (g.young + 1), lerp(0.09, 0.3, saturate(distance(g_frame.cameraPos.xyz, g_frame.prevCameraPos.xyz) * 6 / max(da, 1))))) : now; /* things in front of the air slide over it while the camera moves */
}
[numthreads(8, 8, 1)] void integrate(uint2 id : SV_DispatchThreadID) { // front to back: light that arrives, and how much of the background is left
    if (any(id >= uint2(g.w, g.h))) return; Texture3D<float4> s = ResourceDescriptorHeap[g.scatter]; RWTexture3D<float4> o = ResourceDescriptorHeap[g.result]; float3 L = 0; float T = 1;
    for (uint z = 0; z < g.d; z++) { float4 v = max(s[uint3(id, z)], 0); if (v.w > 1e-6) { float3 sum = v.rgb / v.w * 2; float n = 2; for (int i = 0; i < 8; i++) { const int j = i < 4 ? i : i + 1; const int2 q = int2(id) + (int2(j % 3, j / 3) - 1) * (1 + int(z & 1)); if (any(q < 0) || any(q >= int2(g.w, g.h))) continue; const float4 k = s[uint3(q, z)]; if (k.w > 1e-6) { sum += k.rgb / k.w; n++; } } v.rgb = sum / n * v.w; } const float len = froxelDistance(z + 1) - froxelDistance(z), a = exp(-v.w * len); L += T * v.rgb * (v.w > 1e-6 ? (1 - a) / v.w : len); T *= a; o[uint3(id, z)] = float4(min(L / g_frame.exposure, 60000), T); }
}
