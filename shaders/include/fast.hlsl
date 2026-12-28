// Light of the sky and light from the picture itself, for the mode without rays.
#ifndef CORE_FAST_HLSL
#define CORE_FAST_HLSL
#include "include/sky.hlsl"
#include "include/shadow.hlsl"
float3 skyLight(float3 n) { // light of the sky on a white surface with this normal, from 9 coefficients
    StructuredBuffer<float4> c = ResourceDescriptorHeap[g_frame.skySh]; const float3 s = c[0].rgb * 0.282095 + (2.0 / 3) * 0.488603 * (c[1].rgb * n.y + c[2].rgb * n.z + c[3].rgb * n.x) + 0.25 * (1.092548 * (c[4].rgb * n.x * n.y + c[5].rgb * n.y * n.z + c[7].rgb * n.x * n.z) + c[6].rgb * 0.315392 * (3 * n.z * n.z - 1) + c[8].rgb * 0.546274 * (n.x * n.x - n.y * n.y)); return max(s, 0);
}
// Below is the lit ground, around are lit things of about the same colour, and what hides the sky throws some light back as well
float3 bounceLight(float3 n, float open) { return g_frame.groundColor.rgb * ((0.5 - 0.5 * n.y) * (0.2 + 0.6 * open) + 0.16 * (1 - abs(n.y)) * open + 0.22 * (1 - open)); }
float3 ambientLight(float3 n, float open) { return skyLight(n) * open + bounceLight(n, open); }
// Follows a ray through the depth of the picture. uv: where it ended. false: left the picture or passed behind something
bool screenRay(Texture2D<float> depth, float3 p, float3 d, float dither, uint steps, float reach, out float2 uv) {
    const float2 size = float2(g_frame.renderW, g_frame.renderH); uv = 0; float a = 0; const float z0 = mul(g_frame.worldToClipNoJitter, float4(p, 1)).w, dz = mul(g_frame.worldToClipNoJitter, float4(d, 0)).w; if (dz < 0) reach = min(reach, (z0 - g_frame.cameraPos.w) / -dz * 0.98);
    for (uint i = 0; i < steps; i++) {
        const float b = reach * sq((i + dither) / steps); const float4 q = mul(g_frame.worldToClipNoJitter, float4(p + d * b, 1)); const float2 t = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); if (any(t <= 0) || any(t >= 1) || q.w <= 0) return false; const float z = depth[uint2(t * size)], thick = 0.12 + (b - a) * 1.2 + q.w * 0.01;
        if (z > 0 && q.w > z + 0.01 && q.w < z + thick) { float lo = a, hi = b; for (uint j = 0; j < 4; j++) { const float m = (lo + hi) * 0.5; const float4 r = mul(g_frame.worldToClipNoJitter, float4(p + d * m, 1)); const float2 k = float2(r.x / r.w * 0.5 + 0.5, 0.5 - r.y / r.w * 0.5); const float y = depth[uint2(k * size)]; if (y > 0 && r.w > y + 0.01) { hi = m; uv = k; } else lo = m; } if (all(uv == 0)) uv = t; return true; }
        a = b;
    } return false;
}
float3 farReflection(float3 p, float3 n, float3 d, float rough, float turn, float3 solid) { // what the picture does not show: the sky, unless something is in the way. solid: light of what hides it
    { float3 seen; float hit; if (glowOnTheWay(p, n, d, 0, turn, seen, hit)) solid = seen; } float open = openness(p, n, d, turn); if (g_frame.shadowMap != NO_INDEX && d.y < 0.9 && open > 0) for (uint i = 0; i < 6; i++) { const float t = 30 * sq((i + 0.3 + 0.7 * turn) / 6); const float3 q = p + d * t; if (max(topHeight(SHADOW_TOP, q.xz), topHeight(SHADOW_LEAVES, q.xz) - 0.4) > q.y + 0.1 + 0.02 * t) { open = 0; break; } }
    return lerp(solid, skyRadiance(d, rough * 5), open);
}
#endif
