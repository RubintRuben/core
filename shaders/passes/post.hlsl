// Exposure histogram, bloom and the final tone mapping pass with the editor overlay.
#include "include/common.hlsl"
struct Push { uint a, b, c, d; float4 p0, p1, p2; uint4 q; float4 p3; };
ConstantBuffer<Push> g : register(b0);
#define BINS 128
groupshared uint gs_bins[BINS];
[numthreads(16, 16, 1)] void histogram(uint2 px : SV_DispatchThreadID, uint gi : SV_GroupIndex) { // a = colour, b = output bins
    if (gi < BINS) gs_bins[gi] = 0; GroupMemoryBarrierWithGroupSync(); uint2 size = uint2(g_frame.displayW, g_frame.displayH), q = px * 2;
    if (all(q < size)) { Texture2D<float4> t = ResourceDescriptorHeap[g.a]; float l = luminance(t[q].rgb) / g_frame.exposure; float2 d = (float2(q) / size - 0.5) * 2; uint w = uint(lerp(16, 4, saturate(dot(d, d)))); uint b = l < 1e-7 ? 0 : uint(clamp((log2(l) + 20) / 32 * (BINS - 1) + 1, 1, BINS - 1)); InterlockedAdd(gs_bins[b], w); }
    GroupMemoryBarrierWithGroupSync(); if (gi < BINS && gs_bins[gi]) { RWByteAddressBuffer o = ResourceDescriptorHeap[g.b]; o.InterlockedAdd(gi * 4, gs_bins[gi]); }
}
[numthreads(8, 8, 1)] void bloomDown(uint2 px : SV_DispatchThreadID) { // a = source srv, b = target uav, p0 = target size, source texel; q.x = first level
    if (any(px >= uint2(g.p0.xy))) return; Texture2D<float4> t = ResourceDescriptorHeap[g.a]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; float2 uv = (px + 0.5) / g.p0.xy, d = g.p0.zw;
    #define S(x, y) t.SampleLevel(s_clamp, uv + float2(x, y) * d, 0).rgb
    float3 e = S(0, 0), j = S(-1, -1), k = S(1, -1), l = S(-1, 1), m = S(1, 1), a = S(-2, -2), b = S(0, -2), c = S(2, -2), dd = S(-2, 0), f = S(2, 0), gg = S(-2, 2), h = S(0, 2), i = S(2, 2);
    float3 r; if (g.q.x) { float3 b0 = (j + k + l + m) / 4, b1 = (a + b + dd + e) / 4, b2 = (b + c + e + f) / 4, b3 = (dd + e + gg + h) / 4, b4 = (e + f + h + i) / 4; float w0 = 0.5 / (1 + luminance(b0)), w1 = 0.125 / (1 + luminance(b1)), w2 = 0.125 / (1 + luminance(b2)), w3 = 0.125 / (1 + luminance(b3)), w4 = 0.125 / (1 + luminance(b4)); r = (b0 * w0 + b1 * w1 + b2 * w2 + b3 * w3 + b4 * w4) / (w0 + w1 + w2 + w3 + w4); }
    else r = e * 0.125 + (a + c + gg + i) * 0.03125 + (b + dd + f + h) * 0.0625 + (j + k + l + m) * 0.125; if (g.q.y) { const float top = max3(r); r *= max(top - 1, 0) / max(top, 1e-4); } o[px] = float4(min(finite3(r), 1000), 1);
}
[numthreads(8, 8, 1)] void bloomUp(uint2 px : SV_DispatchThreadID) { // a = smaller mip, b = target uav (read-modify-write)
    if (any(px >= uint2(g.p0.xy))) return; Texture2D<float4> t = ResourceDescriptorHeap[g.a]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; float2 uv = (px + 0.5) / g.p0.xy, d = g.p0.zw;
    float3 r = S(0, 0) * 4 + (S(-1, 0) + S(1, 0) + S(0, -1) + S(0, 1)) * 2 + S(-1, -1) + S(1, -1) + S(-1, 1) + S(1, 1); o[px] = float4(lerp(o[px].rgb, r / 16, g.p1.x), 1);
}
float3 agx(float3 c, float punch) { // Troy Sobotka's AgX, polynomial fit by Benjamin Wrensch
    c = mul(float3x3(0.842479062253094, 0.0784335999999992, 0.0792237451477643, 0.0423282422610123, 0.878468636469772, 0.0791661274605434, 0.0423756549057051, 0.0784336, 0.879142973793104), c);
    c = saturate((log2(max(c, 1e-10)) + 12.47393) / (4.026069 + 12.47393)); float3 x2 = c * c, x4 = x2 * x2; c = 15.5 * x4 * x2 - 40.14 * x4 * c + 31.96 * x4 - 6.868 * x2 * c + 0.4298 * x2 + 0.1191 * c - 0.00232;
    float l = luminance(c); c = pow(max(c, 0), lerp(1, 1.35, punch)); c = l + (c - l) * lerp(1, 1.4, punch); // contrast and saturation look
    c = mul(float3x3(1.19687900512017, -0.0980208811401368, -0.0990297440797205, -0.0528968517574562, 1.15190312990417, -0.0989611768448433, -0.0529716355144438, -0.0980434501171241, 1.15107367264116), c); return pow(saturate(c), 2.2);
}
float3 aces(float3 v) { v = mul(float3x3(0.59719, 0.35458, 0.04823, 0.07600, 0.90834, 0.01566, 0.02840, 0.13383, 0.83777), v); v = (v * (v + 0.0245786) - 0.000090537) / (v * (0.983729 * v + 0.4329510) + 0.238081); return saturate(mul(float3x3(1.60475, -0.53108, -0.07367, -0.10208, 1.10813, -0.00605, -0.00327, -0.07276, 1.07602), v)); }
float3 neutral(float3 c) { float x = min(c.r, min(c.g, c.b)), o = x < 0.08 ? x - 6.25 * x * x : 0.04; c -= o; float p = max3(c); if (p < 0.76) return c; float d = 0.24, n = 1 - d * d / (p + d - 0.76); c *= n / p; return lerp(c, n, 1 - 1 / (0.15 * (p - n) + 1)); }
float3 exact(float3 c) { const float p = max3(c); return p <= 1 ? c : lerp(c / p, 1, 1 - 1 / (0.2 * (p - 1) + 1)); } // 2D: colours stay as painted, only light above white fades to white
float3 oetf(float3 c) { return select(c <= 0.0031308, c * 12.92, 1.055 * pow(max(c, 1e-6), 1 / 2.4) - 0.055); }
float selected(float2 p) { Texture2D<float> t = ResourceDescriptorHeap[g.q.x]; return t[clamp(int2(p), 0, int2(g_frame.displayW, g_frame.displayH) - 1)]; } // 1 = selected, 0.5 = selected, but behind something
// The lens of a small camera. p3: distortion, dark rim, blur towards the rim, noise of the video
float2 lensUv(float2 q, float tanD) { const float r = length(q), th = max(atan(tanD) * g.p3.x, 1e-3); return q * (r > 1e-4 ? tan(min(r * th, 1.45)) / tan(th) / r : th / tan(th)); } // equal angles instead of equal distances: straight lines bend, the middle comes closer
float3 lens(Texture2D<float4> t, float2 uv, float2 size, out float dark, out float3 glow, out float2 m) {
    const float2 a = float2(size.x / size.y, 1), k = a / length(a); const float2 q = (uv - 0.5) * 2 * k; const float r = length(q), tanD = 0.5 * length(float2(length(g_frame.rayDx.xyz), length(g_frame.rayDy.xyz))); m = lensUv(q, tanD) / k * 0.5 + 0.5;
    const float edge = smoothstep(0.35, 1.05, r), blur = g.p3.z * edge * edge * 0.007; const float2 dir = q / max(r, 1e-3) / k * 0.5 * g.p2.x * 0.0035 * r * r; float3 c;
    if (blur * size.y < 0.6) { c = max(catmullRom(t, m, size).rgb, 0); const float2 e = 1 / size; const float3 n = t.SampleLevel(s_clamp, m + float2(0, -e.y), 0).rgb + t.SampleLevel(s_clamp, m + float2(0, e.y), 0).rgb + t.SampleLevel(s_clamp, m + float2(e.x, 0), 0).rgb + t.SampleLevel(s_clamp, m + float2(-e.x, 0), 0).rgb; const float3 s = c * 4 - n; c = clamp(c + s * g.p1.w * 0.22, c * 0.5, c * 1.6 + 0.001); if (g.p2.x > 0) { c.r = t.SampleLevel(s_clamp, m + dir, 0).r; c.b = t.SampleLevel(s_clamp, m - dir, 0).b; } }
    else { c = 0; float3 w = 0; for (int i = 0; i < 12; i++) { const float l = sqrt((i + 0.5) / 12), b = i * 2.39996, f = (i + 0.5) / 6 - 1; const float3 h = saturate(1 - abs(f - float3(0.66, 0, -0.66)) * 1.5) + 0.02; c += t.SampleLevel(s_clamp, m + float2(cos(b), sin(b)) * l * blur / a + dir * f * 1.5, 0).rgb * h; w += h; } c /= w; } // every sample has a colour of the rainbow and lies a bit further out or in
    const float d = r / lerp(1.3, 0.93, g.p3.y); dark = g.p3.y > 0 ? smoothstep(1.0, 0.94, d) * lerp(1, smoothstep(1.02, 0.45, d) * 0.45 + 0.55, g.p3.y) : 1; glow = 0;
    if (g.p3.y > 0 && d > 0.93) { Texture2D<float4> b = ResourceDescriptorHeap[g.c]; const float2 at = q / max(r, 1e-3) / k * 0.5 * 0.72; glow = (b.SampleLevel(s_clamp, 0.5 + at, 3).rgb * 0.028 + b.SampleLevel(s_clamp, 0.5 - at, 3).rgb * 0.01) * smoothstep(0.94, 0.985, d) * (0.35 + 0.65 * exp(-sq((d - 1.02) * 28))) * g.p3.y; } // the ring in front of the glass catches some of the light
    return c;
}
float3 video(float3 c, uint2 px, float amount) { // noise of a small sensor and blocks of the compression, in display values
    const uint f = g_frame.frameIndex / 2; const uint2 b = px / 2, m = px / 8; const uint h = pcg(b.x + pcg(b.y + pcg(f))), h2 = pcg(px.x + pcg(px.y + pcg(f + 77))), h3 = pcg(m.x + pcg(m.y + pcg(f / 4 + 5))); const float l = luminance(c), k = amount * (0.25 + 0.75 * sqrt(saturate(1 - l))) * smoothstep(-0.02, 0.12, l);
    const float3 chroma = float3(h & 1023, (h >> 10) & 1023, h >> 22) / 1023 - 0.5; c += (chroma - dot(chroma, 0.333)) * 0.05 * k + (float(h2 >> 8) / 16777216.0 - 0.5) * 0.055 * k + (float(h3 >> 8) / 16777216.0 - 0.5) * 0.012 * k; return c;
}
// a = colour, b = output, c = bloom, d = view depth. p0: bloom, tonemapper, vignette, grain. p1: saturation, contrast, temperature, sharpness. p2: chromatic aberration, punch, overlay grid, outline
[numthreads(8, 8, 1)] void tonemap(uint2 px : SV_DispatchThreadID) {
    float2 size = float2(g_frame.displayW, g_frame.displayH); if (any(px >= uint2(size))) return; Texture2D<float4> t = ResourceDescriptorHeap[g.a]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.b]; float2 uv = (px + 0.5) / size, cc = uv - 0.5; float3 c = t[px].rgb, glow = 0; float dark = 1; const bool lensed = any(g.p3.xyz > 0); float2 from = uv; if (lensed) c = lens(t, uv, size, dark, glow, from);
    if (g.p2.x > 0 && !lensed) { float2 k = cc * dot(cc, cc) * g.p2.x * 0.05; c.r = t.SampleLevel(s_clamp, uv + k, 0).r; c.b = t.SampleLevel(s_clamp, uv - k, 0).b; }
    if (g.p1.w > 0 && !lensed) { int2 q = px, hi = int2(size) - 1; float3 n = t[clamp(q + int2(0, -1), 0, hi)].rgb, s = t[clamp(q + int2(0, 1), 0, hi)].rgb, e = t[clamp(q + int2(1, 0), 0, hi)].rgb, w = t[clamp(q + int2(-1, 0), 0, hi)].rgb; float3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w))), amp = sqrt(saturate(min(mn, 2 - mx) / max(mx, 1e-4))); float3 k = -amp * g.p1.w * 0.2; c = clamp((c + (n + s + e + w) * k) / (1 + 4 * k), mn, mx); }
    if (g.p0.x > 0) { Texture2D<float4> bl = ResourceDescriptorHeap[g.c]; const float3 k = bl.SampleLevel(s_clamp, from, 0).rgb; c = g.p0.y == 4 ? c + k * g.p0.x : lerp(c, k, g.p0.x); }
    if (g.q.y) { // Local exposure: like the eye, dark corners and bright windows each get some exposure of their own. The blurred picture says how bright a place is; what is brighter than its surroundings counts itself, or it would get a halo
        Texture2D<float4> bl = ResourceDescriptorHeap[g.c]; const float base = log2(max(max(luminance(bl.SampleLevel(s_clamp, from, 2).rgb), luminance(c) * 0.4), 1e-4) / 0.18), k = asfloat(g.q.y); c *= exp2(base < 0 ? min(-base * k * smoothstep(0, -2.5, base), 2.6) : -base * k * 0.6); }
    c = c * dark + glow; c *= float3(1 + g.p1.z * 0.15, 1, 1 - g.p1.z * 0.15); c *= lerp(1, smoothstep(0.85, 0.2, length(cc * float2(1, 0.8))), g.p0.z); float l = luminance(c); c = max(l + (c - l) * g.p1.x, 0); c = 0.18 * pow(c / 0.18, g.p1.y);
    int op = int(g.p0.y); c = op == 0 ? agx(c, g.p2.y) : op == 1 ? aces(c * 0.8) : op == 2 ? neutral(c) : op == 4 ? exact(c) : saturate(c); c = oetf(c); if (g.p3.w > 0) c = video(c, px, g.p3.w);
    if (g.p2.z > 0) { // ground grid at y = 0
        float3 ray = g_frame.rayCorner.xyz + uv.x * g_frame.rayDx.xyz + uv.y * g_frame.rayDy.xyz; float h = -g_frame.cameraPos.y / ray.y; Texture2D<float> dT = ResourceDescriptorHeap[g.d]; float2 rs = float2(g_frame.renderW, g_frame.renderH);
        if (h > 0 && h < 2000) { // line width from the exact screen-space derivatives of the ground position
            float2 p = g_frame.cameraPos.xz + ray.xz * h, dx = h * (g_frame.rayDx.xz - ray.xz * (g_frame.rayDx.y / ray.y)) / size.x, dy = h * (g_frame.rayDy.xz - ray.xz * (g_frame.rayDy.y / ray.y)) / size.y, w = max(sqrt(dx * dx + dy * dy), 1e-6);
            float2 l1 = saturate(1 - abs(frac(p - 0.5) - 0.5) / w) * saturate(1 - w * 6), l10 = saturate(1.15 - abs(frac(p / 10 - 0.5) - 0.5) * 10 / w) * saturate(1 - w * 0.6), ax = saturate(1.6 - abs(p) / w) * saturate(1 - w * 0.6); float f = exp(-h * 0.012);
            float a = max(max(l1.x, l1.y) * 0.2, max(l10.x, l10.y) * 0.38); float3 gc = luminance(c) > 0.4 ? 0.12 : 0.85; if (ax.y > 0) { gc = lerp(gc, float3(0.92, 0.3, 0.32), ax.y); a = max(a, ax.y * 0.85); } if (ax.x > 0) { gc = lerp(gc, float3(0.33, 0.5, 0.95), ax.x); a = max(a, ax.x * 0.85); } 
            if (a * f > 0.004) { bool seen = false; int2 q = int2(uv * rs + float2(g_frame.jitterX, g_frame.jitterY)); for (int i = 0; i < 9 && !seen; i++) { float sd = dT[clamp(q + int2(i % 3, i / 3) - 1, 0, int2(rs) - 1)]; seen = sd <= 0 || h < sd * 1.004; } if (seen) c = lerp(c, gc, a * f * g.p2.z); } } // 3x3: the depth buffer is jittered and smaller than the display
    }
    if (g.p2.w > 0) { // the outline is the edge of the slightly blurred shape of the selection
        const float2 rp = px + 0.5; const float r = max(size.y / 540, 1.5), first = selected(rp); float sum = first > 0, top = first, differ = 0; for (int i = 0; i < 4; i++) { const float e = selected(rp + float2(i & 1 ? r : -r, i & 2 ? r : -r)); sum += e > 0; top = max(top, e); differ += abs(float(e > 0) - float(first > 0)); }
        if (differ > 0) { for (int k = 0; k < 12; k++) { const float a = k * (PI / 6) + 0.26, e = selected(rp + float2(cos(a), sin(a)) * r * (k & 1 ? 0.55 : 1)); sum += e > 0; top = max(top, e); } const float m = sum / 17; c = lerp(c, float3(1, 0.62, 0.2), smoothstep(0.04, 0.3, m) * (1 - smoothstep(0.7, 0.96, m)) * (top > 0.75 ? 1 : 0.3)); }
    }
    uint r = pcg(px.x + pcg(px.y + pcg(g_frame.frameIndex))); float n = float(r >> 8) / 16777216.0 - 0.5; c += n * (1.0 / 255 + g.p0.w * 0.06 * (1 - luminance(c))); o[px] = float4(saturate(c), 1);
}
[numthreads(1, 1, 1)] void pick() { // a = visibility, b = output buffer, c = visible list, d = view depth, q.xy = pixel
    RWByteAddressBuffer o = ResourceDescriptorHeap[g.b]; Texture2D<uint> v = ResourceDescriptorHeap[g.a]; Texture2D<float> dT = ResourceDescriptorHeap[g.d]; uint id = v[g.q.xy]; if (g.q.z != NO_INDEX) { Texture2D<uint> w = ResourceDescriptorHeap[g.q.z]; const uint over = w[g.q.xy]; if (over) id = over; } if (!id) { o.Store4(0, uint4(NO_INDEX, 0, 0, 0)); return; }
    StructuredBuffer<uint2> l = ResourceDescriptorHeap[g.c]; float d = dT[g.q.xy]; float3 p = worldFromDepth(g.q.xy, d); o.Store4(0, uint4(loadInstance(l[(id - 1) >> 7].x).entity, asuint(p)));
}
