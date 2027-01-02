// Falling rain: streaks on six shells around the camera, hidden by what stands in front and missing below roofs, and drops that burst on the ground.
#include "include/fast.hlsl"
struct Push { uint picture, depth, normal; float time; };
ConstantBuffer<Push> g : register(b0);
float h1(float2 p) { const uint2 q = uint2(int2(floor(p))); return float(pcg(q.x + pcg(q.y)) >> 8) / 16777216.0; }
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.displayW) || px.y >= uint(g_frame.displayH)) return; RWTexture2D<float4> o = ResourceDescriptorHeap[g.picture]; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; const float2 uv = (float2(px) + 0.5) / float2(g_frame.displayW, g_frame.displayH); const float3 ray = primaryRay(uv), eye = g_frame.cameraPos.xyz; const uint2 rp = uint2(uv * float2(g_frame.renderW, g_frame.renderH)); const float z = dT[rp], scene = z > 0 ? z : 1e5, rain = g_frame.weather.x, perPixel = 2 * length(g_frame.rayDy.xyz) / g_frame.displayH * 0.5;
    const float flat = length(ray.xz); float a = 0; const float2 wind = g_frame.wind.xy * g_frame.wind.z * 1.6;
    if (flat > 0.12) for (uint k = 0; k < 6; k++) {
        const float r = 1.5 * pow(1.65, k), t = r / flat; if (t > scene) break; const float3 p = eye + ray * t; const float2 side = float2(-ray.z, ray.x) / flat; const float lean = dot(wind, side) / 8.5, turn = atan2(ray.z, ray.x) + 0.37 * k;
        const float w = 0.045 * (1 + 0.42 * k), u = (turn * r - lean * p.y) / w, col = floor(u), fall = 7.5 + 2 * h1(float2(col, k * 7.0)), len = 0.9 + 0.5 * k; const float v = (p.y + fall * g.time) / len + h1(float2(col, k + 40.0)) * 17, row = floor(v); if (h1(float2(col + 0.3, row + k * 91.0)) > 0.45 + 0.55 * rain) continue;
        const float x = abs(frac(u) - 0.5 - (h1(float2(col, row + 9.0)) - 0.5) * 0.7) * w, y = frac(v), thick = max(0.0008, t * perPixel * 0.5), streak = smoothstep(0, 0.05, y) * smoothstep(0.24 / (1 + 0.35 * k), 0.06, y); if (streak <= 0 || x > thick * 2) continue;
        if (max(topHeight(SHADOW_TOP, p.xz), -1e5) > p.y) continue; a += exp(-sq(x / thick) * 2) * streak * (0.0008 / thick) * (k == 0 ? 0.55 : 0.8);
    }
    float splash = 0; if (z > 0 && z < 14) { Texture2D<float4> nT = ResourceDescriptorHeap[g.normal]; const float3 n = octDecode(nT[rp].zw), p = eye + ray * z; if (n.y > 0.6 && topHeight(SHADOW_TOP, p.xz) < p.y + 0.35) for (uint k = 0; k < 2; k++) { const float2 q = p.xz * (7 + 3 * k) + k * 5.3, c = floor(q); const float t = g.time * 3.4 + h1(c + 3.0 * k), e = frac(t); if (h1(c + floor(t) * 13.0) > 0.12 + 0.5 * rain) continue; const float2 m = float2(h1(c + floor(t) * 5.0), h1(c + floor(t) * 9.0 + 77.0)) * 0.6 + 0.2; const float d = length(q - c - m), size = 0.025 + e * 0.07; splash += exp(-sq(d / size)) * sq(1 - e) * (0.6 + 0.4 * sin(d * 160)); } splash *= saturate(1.4 - z / 10) * 0.28 * rain; }
    if (a + splash <= 0.002) return; const float3 light = lerp(luminance(skyRadiance(normalize(float3(0.2, 1, 0.1)), 4)), skyRadiance(normalize(float3(0.2, 1, 0.1)), 4), 0.35) * 0.85 + g_frame.sunColor.rgb * 0.05; float4 c = o[px]; c.rgb = lerp(c.rgb, light * g_frame.exposure, saturate(a * lerp(0.13, 0.34, rain) + splash)); /* a drizzle is hardly seen, only felt */ o[px] = c;
}
