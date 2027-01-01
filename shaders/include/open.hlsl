// What the picture itself knows about how open a place is, and where the wide highlight of a rough surface comes from. Needs `g` with motion and prevDepth
// What hides the light closer than the distance between two probes: they are too far apart to notice it
float closeOpenness(Texture2D<float> dT, uint2 px, float depth, float3 p, float3 n, float3 v, float radius, uint many, float reach) { // many: directions, more of them where no picture before can help
    const float turn = frac(52.9829189 * frac(dot(float2(px) + 5.588238 * (g_frame.frameIndex & 63), float2(0.06711056, 0.00583715)))), jump = frac(turn * 7.13 + 0.37 * (g_frame.frameIndex & 15)); float open = 0;
    for (uint k = 0; k < many; k++) {
        const float phi = (k + turn) * PI / many, start = frac(jump + k * 0.618034); const float2 w = float2(cos(phi), sin(phi)); const float3 dir = g_frame.view[0].xyz * w.x - g_frame.view[1].xyz * w.y, ortho = dir - v * dot(dir, v), axis = normalize(cross(ortho, v)), pn = n - axis * dot(n, axis); const float len = max(length(pn), 1e-4), cn = saturate(dot(pn, v) / len), N = sign(dot(ortho, pn)) * acos(cn), an = dot(axis, n); const float3 slide = (axis - n * an) / max(1 - an * an, 0.05); // a pixel is never exactly in the plane that is looked at. Moved there along the surface it keeps its height above it, or every flat ceiling would hide itself a little and show dots
        float2 h = float2(cos(N - PI / 2), cos(N + PI / 2)); for (uint s = 0; s < 2; s++) for (uint j = 0; j < 3; j++) { const float2 at = float2(px) + 0.5 + w * (s ? 1.0 : -1.0) * (1 + reach * (j + start) / 3); if (any(at < 0) || at.x >= g_frame.renderW || at.y >= g_frame.renderH) continue; const float z = dT[uint2(at)]; if (z <= 0) continue; float3 d = worldFromDepth(uint2(at), z) - p; d -= slide * dot(d, axis); const float l = length(d), f = saturate(l / radius * 1.6 - 0.6); h[s] = max(h[s], lerp(dot(d, v) / max(l, 1e-5), s ? cos(N + PI / 2) : cos(N - PI / 2), f)); }
        const float h0 = N + max(-acos(clamp(h.x, -1, 1)) - N, -PI / 2), h1 = N + min(acos(clamp(h.y, -1, 1)) - N, PI / 2); open += len * 0.25 * ((-cos(2 * h0 - N) + cn + 2 * h0 * sin(N)) + (-cos(2 * h1 - N) + cn + 2 * h1 * sin(N)));
    } return saturate(open / many);
}
bool shownBefore(uint2 px, float3 p) { // was this place in the last picture?
    if (!g_frame.historyValid) return false; Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; Texture2D<float> pD = ResourceDescriptorHeap[g.prevDepth]; const int2 t = int2(floor(float2(px) + mv[px] + 0.5)); if (any(t < 0) || t.x >= int(g_frame.renderW) || t.y >= int(g_frame.renderH)) return false;
    const float z = pD[t], expected = lastDepth(px, p); return z > 0 && abs(z - expected) <= 0.03 * expected + 0.02;
}
float highlightOpen(float open, float nv, float rough) { return max(saturate(pow(nv + open, exp2(-16 * rough - 1)) - 1 + open), 0.02); }
// The wide highlight of a rough surface has two parts. What comes from the front leaves in a wide lobe that turns to the normal the rougher the surface is. What every material mirrors at flat angles (Schlick) comes from about 70 degrees on the far side, however rough it is: walls and ceilings shine next to a window
struct Highlight { float3 main, flat; float wide, share; };
Highlight highlightOf(float3 n, float3 v, float rough, float metallic) {
    Highlight h; const float nv = clamp(dot(n, v), 0.01, 1), r = rough; const float2 ab = envBrdf(nv, r); const float f0 = lerp(0.04, 0.7, metallic); h.share = ab.y / max(f0 * ab.x + ab.y, 1e-4); h.wide = saturate(2.6 * (r - 0.42) + 0.5 * (1 - nv) * sq(1 - nv));
    const float turn = saturate(0.948 + nv * (0.818 - 0.67 * nv) + r * (-1.032 + nv * (0.553 + 0.652 * nv)) + r * r * (0.042 - 1.325 * nv)); h.main = normalize(lerp(n, reflect(-v, n), turn)); // fitted to the mean direction of the light in both parts
    const float3 along = n * nv - v; const float c = lerp(0.26, 0.375, saturate((r - 0.35) * 3.3)); h.flat = normalize(n * c + along * rsqrt(max(dot(along, along), 1e-6)) * sqrt(1 - c * c)); return h;
}
