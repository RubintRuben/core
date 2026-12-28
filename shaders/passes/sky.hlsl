#include "include/sky.hlsl"
struct Push { uint output, transmittance, multiScatter; float haze; float3 sunDir; float groundAlbedo; float3 sunIlluminance; float cameraHeight; };
ConstantBuffer<Push> g : register(b0);

[numthreads(8, 8, 1)] void transmittance(uint2 px : SV_DispatchThreadID) { // 256 x 64
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; float2 uv = (px + 0.5) / float2(256, 64);
    float H = sqrt(RT * RT - RG * RG), rho = H * uv.y, r = sqrt(rho * rho + RG * RG), d0 = RT - r, d = d0 + uv.x * (rho + H - d0), mu = d == 0 ? 1 : clamp((H * H - rho * rho - d * d) / (2 * r * d), -1, 1);
    float3 p = float3(0, r, 0), dir = float3(sqrt(1 - mu * mu), mu, 0), od = 0; float t = max(raySphere(p, dir, RT), 0), dt = t / 40;
    for (int i = 0; i < 40; i++) od += sampleMedium(max(length(p + dir * (i + 0.5) * dt) - RG, 0), g.haze).extinction * dt;
    o[px] = float4(exp(-od), 1);
}
struct Scatter { float3 lum, multi, trans; };
Scatter integrate(float3 p, float3 dir, float3 sun, int steps, bool useMulti) {
    Scatter s; s.lum = s.multi = 0; s.trans = 1; float ground = raySphere(p, dir, RG), t = ground > 0 ? ground : raySphere(p, dir, RT); if (t <= 0) return s;
    float c = dot(dir, sun), pm = phaseMie(c), pr = phaseRayleigh(c), prev = 0;
    for (int i = 0; i < steps; i++) {
        float t1 = t * sq((i + 1.0) / steps), dt = t1 - prev; float3 q = p + dir * (prev + dt * 0.3); prev = t1; float h = max(length(q) - RG, 0);
        Medium m = sampleMedium(h, g.haze); float3 T = exp(-m.extinction * dt), sunT = sunTransmittance(g.transmittance, q, sun), S, ms = 0;
        if (useMulti) { Texture2D<float4> lut = ResourceDescriptorHeap[g.multiScatter]; float2 uv = float2(dot(normalize(q), sun) * 0.5 + 0.5, h / (RT - RG)); ms = lut.SampleLevel(s_clamp, uv * (31.0 / 32) + 0.5 / 32, 0).rgb; S = sunT * (m.rayleigh * pr + m.mie * pm) + ms * (m.rayleigh + m.mie); }
        else S = sunT * (m.rayleigh + m.mie) / (4 * PI);
        float3 ext = max(m.extinction, 1e-7); s.lum += s.trans * (S - S * T) / ext; float3 sc = m.rayleigh + m.mie; s.multi += s.trans * (sc - sc * T) / ext; s.trans *= T;
    }
    if (ground > 0) { float3 q = p + dir * t, n = normalize(q); s.lum += s.trans * sunTransmittance(g.transmittance, q + n * 0.001, sun) * saturate(dot(n, sun)) * g.groundAlbedo / PI; }
    return s;
}
[numthreads(8, 8, 1)] void multiScatter(uint2 px : SV_DispatchThreadID) { // 32 x 32
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; float2 uv = saturate((px + 0.5 - 0.5) / 31.0); float c = uv.x * 2 - 1; float3 sun = float3(sqrt(1 - c * c), c, 0), p = float3(0, RG + uv.y * (RT - RG - 0.02) + 0.01, 0), L = 0, f = 0;
    const int N = 64; for (int i = 0; i < N; i++) { float z = 1 - (2 * i + 1.0) / N, r = sqrt(1 - z * z), a = 2.39996323 * i; Scatter s = integrate(p, float3(r * cos(a), z, r * sin(a)), sun, 20, false); L += s.lum / N; f += s.multi / N; }
    o[px] = float4(L / (1 - f), 1);
}
[numthreads(8, 8, 1)] void skyView(uint2 px : SV_DispatchThreadID) { // 192 x 108
    RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; float2 uv = saturate(px / float2(191, 107)); float az = uv.x * uv.x * PI, v = uv.y * 2 - 1, el = sign(v) * v * v * PI / 2;
    float3 sun = normalize(float3(length(g.sunDir.xz), g.sunDir.y, 0)), dir = float3(cos(el) * cos(az), sin(el), cos(el) * sin(az)), p = float3(0, RG + max(g.cameraHeight, 0.002), 0);
    o[px] = float4(integrate(p, dir, sun, 32, true).lum * g.sunIlluminance, 1);
}
