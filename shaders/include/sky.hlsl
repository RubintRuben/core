// Physically based atmosphere (Hillaire 2020). Distances in kilometres. The luminance LUT is scaled by the sun illuminance outside the atmosphere.
#ifndef CORE_SKY_HLSL
#define CORE_SKY_HLSL
#include "include/common.hlsl"
static const float RG = 6360, RT = 6460;
struct Medium { float3 rayleigh; float mie; float3 extinction; };
Medium sampleMedium(float h, float haze) {
    float r = exp(-h / 8), m = exp(-h / 1.2) * haze, o = max(0, 1 - abs(h - 25) / 15);
    Medium x; x.rayleigh = float3(5.802, 13.558, 33.1) * 1e-3 * r; x.mie = 0.036 * m; /* haze 1 = a clear day, optical depth 0.05 */ x.extinction = x.rayleigh + x.mie * 1.11 + float3(0.650, 1.881, 0.085) * 1e-3 * o; return x;
}
float raySphere(float3 o, float3 d, float r) { // nearest positive intersection or -1
    float b = dot(o, d), c = dot(o, o) - r * r, D = b * b - c; if (D < 0) return -1; D = sqrt(D); return -b - D > 0 ? -b - D : (-b + D > 0 ? -b + D : -1);
}
float2 transmittanceUv(float r, float mu) {
    float H = sqrt(RT * RT - RG * RG), rho = sqrt(max(0, r * r - RG * RG)), D = r * r * (mu * mu - 1) + RT * RT, d = max(0, -r * mu + sqrt(max(D, 0)));
    return float2((d - (RT - r)) / (rho + H - (RT - r)), rho / H);
}
float3 sunTransmittance(uint lut, float3 p, float3 sun) { float r = length(p), mu = dot(p, sun) / r; Texture2D<float4> t = ResourceDescriptorHeap[lut]; return raySphere(p, sun, RG) > 0 && mu < 0 ? 0 : t.SampleLevel(s_clamp, transmittanceUv(r, mu), 0).rgb; }
float phaseMie(float c) { float g = 0.8; return 3 / (8 * PI) * (1 - g * g) * (1 + c * c) / ((2 + g * g) * pow(max(1 + g * g - 2 * g * c, 1e-4), 1.5)); }
float phaseRayleigh(float c) { return 3 / (16 * PI) * (1 + c * c); }

// Sky view LUT mapping: u = azimuth relative to the sun, v = non linear elevation around the horizon
float2 skyViewUv(float3 dir, float3 sun) {
    float el = asin(clamp(dir.y, -1, 1)); float v = 0.5 + 0.5 * sign(el) * sqrt(abs(el) / (PI / 2));
    float2 a = normalize(dir.xz + 1e-6), b = normalize(sun.xz + float2(1e-6, 0)); float az = acos(clamp(dot(a, b), -1, 1)); return float2(sqrt(az / PI), v);
}
float3 envMapRadiance(float3 dir, float lod) {
    Texture2D<float4> t = ResourceDescriptorHeap[g_frame.envMap]; float u = atan2(dir.x, -dir.z) / (2 * PI) + 0.5 + g_frame.envRotation; return t.SampleLevel(s_wrap, float2(u, acos(clamp(dir.y, -1, 1)) / PI), lod).rgb * g_frame.envIntensity;
}
float2 cloudUv(float3 d) { const float2 p = d.xz / (abs(d.x) + abs(d.y) + abs(d.z)); return float2(p.x + p.y, p.x - p.y) * 0.5 + 0.5; }
float3 cloudDirection(float2 uv) { const float2 q = uv * 2 - 1, p = float2(q.x + q.y, q.x - q.y) * 0.5; return normalize(float3(p.x, 1 - abs(p.x) - abs(p.y), p.y)); }
float hg(float c, float k) { return (1 - k * k) / (4 * PI * pow(max(1 + k * k - 2 * k * c, 1e-3), 1.5)); }
bool sunEnabledAbove() { return g_frame.sunDirection.y > -0.05; }
float4 clouds(float3 dir, float lod) { if (g_frame.cloudMap == NO_INDEX || dir.y <= 0) return float4(0, 0, 0, 1); Texture2D<float4> t = ResourceDescriptorHeap[g_frame.cloudMap]; return t.SampleLevel(s_clamp, cloudUv(dir), lod); }
float3 skyClear(float3 dir, float lod = 0) { // without the sun disc and the clouds
    if (g_frame.flags & FRAME_FLAG_SKY_ENVMAP) return envMapRadiance(dir, lod);
    Texture2D<float4> t = ResourceDescriptorHeap[g_frame.skyView]; float2 dim = float2(192, 108);
    float2 uv = skyViewUv(float3(dir.x, max(dir.y, 0.0), dir.z), g_frame.sunDirection.xyz); float3 sky = t.SampleLevel(s_clamp, uv * (1 - 1 / dim) + 0.5 / dim, 0).rgb;
    if (dir.y >= 0) return sky;
    return lerp(sky, g_frame.groundColor.rgb, smoothstep(0, 0.03, -dir.y)); // lit ground plane beyond the scene, precomputed on the CPU
}
float3 skyRadiance(float3 dir, float lod = 0) { const float4 c = clouds(dir, lod); return skyClear(dir, lod) * c.a + c.rgb; }
float3 stars(float3 dir) { // a few thousand, of different brightness and colour; drowned by any other light in the sky
    if (max3(g_frame.sunColor.rgb) > 2 || dir.y < 0) return 0; const float3 a = abs(dir); const uint f = a.x > max(a.y, a.z) ? 0 : a.y > a.z ? 1 : 2; const float2 q = (f == 0 ? dir.yz / dir.x : f == 1 ? dir.xz / dir.y : dir.xy / dir.z) * 46 + f * 200.0 + (f == 0 ? step(0, dir.x) : f == 1 ? step(0, dir.y) : step(0, dir.z)) * 700, c = floor(q); const uint h = pcg(uint(int(c.x) + 5000) + pcg(uint(int(c.y) + 5000)));
    if ((h & 7) > 2) return 0; const float2 at = float2(h >> 8 & 255, h >> 16 & 255) / 255.0 * 0.7 + 0.15; const float d = length(q - c - at) / 46, size = max(g_frame.pixelSpread * 0.8, 0.0007), b = float(h >> 24) / 255; return lerp(float3(1, 0.8, 0.62), float3(0.7, 0.82, 1), frac(b * 7.3)) * exp(-sq(d / size) * 2) * (0.002 + 0.05 * pow(b, 9)) * saturate(dir.y * 5) * sq(clouds(dir, 0).a) * sq(0.0009 / size);
}
float3 sunDisc(float3 dir) {
    float c = dot(dir, g_frame.sunDirection.xyz), ca = g_frame.sunDirection.w; if (c < ca || g_frame.sunColor.w <= 0) return 0;
    float r = saturate(acos(min(c, 1)) / g_frame.sunColor.w), mu = sqrt(max(0, 1 - r * r)); return min(sq(sq(clouds(dir, 0).a)) / max(g_frame.weather.w, 0.01) * g_frame.sunColor.rgb / (2 * PI * (1 - ca)) * (0.4 + 0.6 * mu), 20000);
}
float3 applyFog(float3 c, float3 dir, float dist) { // camera rays only
    const bool volume = g_frame.fogVolume != NO_INDEX; const float start = volume ? max(g_frame.fogColor.w, g_frame.fogRange) : g_frame.fogColor.w; float4 near = float4(0, 0, 0, 1); // the grid covers the first part, the formula the rest
    if (volume) { const float4 q = mul(g_frame.worldToClipNoJitter, float4(dir, 0)); Texture3D<float4> t = ResourceDescriptorHeap[g_frame.fogVolume]; const float z = sqrt(saturate(dist / g_frame.fogRange)) * 64; near = t.SampleLevel(s_clamp, float3(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5, (z - 0.5) / 64), 0); near = lerp(float4(0, 0, 0, 1), near, saturate(z)); }
    if (g_frame.fogDensity <= 0) return c * near.a + near.rgb; float k = g_frame.fogHeightFalloff, y0 = g_frame.cameraPos.y + dir.y * start * (volume ? 1 : 0), d = max(dist - start, 0), dy = dir.y * d;
    float od = g_frame.fogDensity * exp(-k * max(y0, -50)) * (abs(k * dy) > 1e-4 ? (1 - exp(-k * dy)) / (k * dy) : 1) * d, T = exp(-max(od, 0));
    float3 amb = skyRadiance(normalize(float3(dir.x, abs(dir.y) * 0.3 + 0.05, dir.z)), 5) + g_frame.sunColor.rgb * phaseMie(dot(dir, g_frame.sunDirection.xyz)) * 0.2; return lerp(amb * g_frame.fogColor.rgb, c, T) * near.a + near.rgb;
}
float3 skyBackground(float3 dir) { return applyFog(skyRadiance(dir) + sunDisc(dir) + stars(dir), dir, 20000); } // what a camera ray sees when it misses
#endif
