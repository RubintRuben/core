// Clouds: a layer between 1.4 and 2.7 km, marched into a map of the upper half of the sky (a sixteenth of it per frame). rgb = light, a = what shines through.
#include "include/sky.hlsl"
struct Push { uint output, noiseTex, size, phase; float2 drift; float cover, whole; uint source; };
ConstantBuffer<Push> g : register(b0);
float cell(int3 c, int n) { const uint3 u = uint3((c % n + n) % n); return float(pcg(u.x + pcg(u.y + pcg(u.z + n * 17))) >> 8) / 16777216.0; }
float value(float3 p, int n) { const float3 q = p * n, i = floor(q); float3 f = q - i; f = f * f * (3 - 2 * f); float s = 0; for (uint k = 0; k < 8; k++) { const int3 o = int3(k & 1, (k >> 1) & 1, k >> 2); const float3 w = lerp(1 - f, f, float3(o)); s += w.x * w.y * w.z * cell(int3(i) + o, n); } return s; }
float worley(float3 p, int n) { const float3 q = p * n, i = floor(q), f = q - i; float d = 1; for (int z = -1; z <= 1; z++) for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { const int3 o = int3(x, y, z), c = int3(i) + o; const float3 r = o + float3(cell(c, n), cell(c + 57, n), cell(c + 113, n)) - f; d = min(d, dot(r, r)); } return 1 - sqrt(d); }
[numthreads(4, 4, 4)] void bake(uint3 id : SV_DispatchThreadID) { // tileable noise: r = the big shapes, g = the frayed edges
    RWTexture3D<float2> o = ResourceDescriptorHeap[g.output]; const float3 p = (id + 0.5) / g.size; const float v = value(p, 4) * 0.5 + value(p, 8) * 0.25 + value(p, 16) * 0.15 + value(p, 32) * 0.1, w = worley(p, 4) * 0.6 + worley(p, 8) * 0.28 + worley(p, 16) * 0.12, d = worley(p, 8) * 0.55 + worley(p, 16) * 0.3 + worley(p, 32) * 0.15; o[id] = float2(saturate((v - 0.28) * 1.6 * 0.55 + w * 0.6), d);
}
static const float BASE = 1.4, TOP = 2.7;
float density(float3 p, bool fine) { // p in km around the camera
    const float h = saturate((p.y - BASE) / (TOP - BASE)); Texture3D<float2> t = ResourceDescriptorHeap[g.noiseTex]; const float3 q = float3(p.x + g.drift.x, p.y * 1.6, p.z + g.drift.y); const float big = t.SampleLevel(s_wrap, q * 0.045 + 0.3, 0).r, n = t.SampleLevel(s_wrap, q * 0.13, 0).r; const float shape = n * 0.72 + big * 0.42, edge = lerp(1.02, 0.22, g.cover);
    float d = saturate((shape * (0.55 + 0.45 * smoothstep(0, 0.12, h)) * lerp(1 - 0.55 * h, 1, g.cover) - edge * 0.78) * 3.4) * smoothstep(0, 0.08, h) * smoothstep(1, 0.7, h); if (fine && d > 0) d = saturate(d - (1 - t.SampleLevel(s_wrap, q * 0.55 + 0.7, 0).g) * 0.4 * (1 - d)); return d;
}
[numthreads(8, 8, 1)] void render(uint2 id : SV_DispatchThreadID) {
    const uint step4 = g.whole > 0 ? 1 : 4; const uint2 px = id * step4 + (g.whole > 0 ? 0 : uint2(g.phase & 3, g.phase >> 2)); if (any(px >= g.size)) return; RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; float3 d = cloudDirection((px + 0.5) / g.size); const float3 sun = g_frame.sunDirection.xyz; d.y = max(d.y, 0.012); d = normalize(d); const float grey = smoothstep(0.5, 1, g.cover);
    const float3 c = float3(0, RG, 0); const float t0 = raySphere(c, d, RG + BASE), t1 = min(raySphere(c, d, RG + TOP), t0 + 14); const uint N = 18; const float dt = (t1 - t0) / N; float t = t0 + dt * (float(pcg(px.x + pcg(px.y)) >> 8) / 16777216.0); float3 L = 0; float T = 1; const float3 above = sunEnabledAbove() ? g_frame.sunColor.rgb / max(g_frame.weather.w, 0.01) : 0; float3 zenith = skyClear(float3(0.2, 0.96, 0.1)) * 1.1; zenith = lerp(zenith, luminance(zenith) * float3(0.95, 1, 1.06) + lerp(above, luminance(above), 0.6) * max(sun.y, 0) * 0.075, grey); /* below a closed cover the light has lost its colour */ const float3 under = g_frame.groundColor.rgb; const float co = dot(d, sun);
    const float phase = 0.7 * hg(co, 0.75) + 0.3 * hg(co, -0.15), wide = hg(co, 0.2);
    for (uint i = 0; i < N && T > 0.01; i++, t += dt) { const float3 p = d * t + float3(0, length(c + d * t) - RG - d.y * t, 0); const float k = density(p, true); if (k <= 0.002) continue; float od = 0, a = 0; for (uint j = 0; j < 5; j++) { const float b = 0.07 * (j + 1); od += density(p + sun * (a + b * 0.5), false) * b; a += b; }
        const float ex = k * 22, tau = od * 22, h = saturate((p.y - BASE) / (TOP - BASE)); const float3 S = above * (phase * exp(-tau) + wide * (0.42 * exp(-tau * 0.22) + 0.10 * exp(-tau * 0.05))) + zenith * (0.35 + 0.65 * h) * lerp(1, 0.55, g.cover) + under * 0.4 * (1 - h); const float e = exp(-ex * dt); L += T * (1 - e) * S; T *= e; }
    const float haze = lerp(exp(-t0 / 28) * smoothstep(0.01, 0.07, d.y), 1, grey); L = lerp(skyClear(d) * (1 - T), L, haze); o[px] = float4(min(finite3(L), 60000), T);
}
[numthreads(8, 8, 1)] void down(uint2 id : SV_DispatchThreadID) { if (any(id >= g.size)) return; RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; Texture2D<float4> s = ResourceDescriptorHeap[g.source]; o[id] = s.SampleLevel(s_clamp, (id + 0.5) / g.size, 0); }
