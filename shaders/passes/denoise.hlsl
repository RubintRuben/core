// Spatio-temporal denoiser used when DLSS Ray Reconstruction is off or unavailable: temporal accumulation with
// variance estimation followed by an edge aware a-trous filter. Works on demodulated lighting.
#include "include/light.hlsl"
struct Push { uint inDiffuse, inSpecular, depth, normal, material, motion, prevDepth, prevNormal; uint histDiffuse, histSpecular, outDiffuse, outSpecular, histMoments, outMoments, step, pass, guide, reservoir; };
ConstantBuffer<Push> g : register(b0);
#define REUSED 2.0
#define EXACT 1.04 // averages in 16 bits are off by a percent or two: that is not noise
float lum(float3 c) { return luminance(c) * g_frame.exposure; }
// Everything is averaged in linear, exposed light: compressing bright samples first would lose the energy of rare ones
float3 expose(float3 c) { return clamp(c * g_frame.exposure, 0, 250); } // the squares have to fit into a 16 bit float (65504)

// The bicubic value, kept inside the range of the four texels around the point. Without that limit bright spots would grow from frame to frame.
float3 sharpen(Texture2D<float4> t, float2 p, int2 b, float2 size) {
    const float3 v0 = t[b].rgb, v1 = t[b + int2(1, 0)].rgb, v2 = t[b + int2(0, 1)].rgb, v3 = t[b + int2(1, 1)].rgb; return clamp(finite3(catmullRom(t, p / size, size)), min(min(v0, v1), min(v2, v3)), max(max(v0, v1), max(v2, v3)));
}

// Where a point that does not move was in the last picture, in pixels. It should show at `cur` now
float2 was(float3 p, float2 cur, float2 size) { const float4 a = mul(g_frame.prevWorldToClipNoJitter, float4(p, 1)), b = mul(g_frame.worldToClipNoJitter, float4(p, 1)); return a.w <= 0 || b.w <= 0 ? cur : cur + (float2(a.x, -a.y) / a.w - float2(b.x, -b.y) / b.w) * 0.5 * size; }
// How round a surface is: one over its radius, in metres. Hollow ones are negative
float curvature(Texture2D<float> dT, Texture2D<float4> nT, int2 px, int2 size, float depth, float3 p, float3 n) {
    float sum = 0, w = 0; for (int i = 0; i < 4; i++) { const int2 q = px + int2(i < 2 ? (i ? 3 : -3) : 0, i < 2 ? 0 : (i == 2 ? 3 : -3)); if (any(q < 0) || any(q >= size)) continue; const float z = dT[q]; if (z <= 0 || abs(z - depth) > 0.1 * depth) continue; const float3 m = octDecode(nT[q].xy); if (dot(m, n) < 0.3) continue; const float3 e = worldFromDepth(q, z) - p; sum += dot(m - n, e); w += dot(e, e); }
    return w > 0 ? clamp(sum / w, -20, 200) : 0;
}

// Here `step` is the longest average in frames: longer where calm pixels only get a path in one of four frames
[numthreads(8, 8, 1)] void temporal(int2 px : SV_DispatchThreadID) {
    int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(px >= size)) return;
    Texture2D<float4> iD = ResourceDescriptorHeap[g.inDiffuse], iS = ResourceDescriptorHeap[g.inSpecular], hD = ResourceDescriptorHeap[g.histDiffuse], hS = ResourceDescriptorHeap[g.histSpecular], hM = ResourceDescriptorHeap[g.histMoments], nT = ResourceDescriptorHeap[g.normal], pN = ResourceDescriptorHeap[g.prevNormal], mT = ResourceDescriptorHeap[g.material];
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth], pD = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outDiffuse], oS = ResourceDescriptorHeap[g.outSpecular], oM = ResourceDescriptorHeap[g.outMoments]; RWTexture2D<uint2> oG = ResourceDescriptorHeap[g.guide];
    float depth = dT[px]; if (depth <= 0) { oD[px] = oS[px] = oM[px] = 0; oG[px] = 0; return; }
    float3 N = octDecode(nT[px].xy); float rough = mT[px].x; { uint2 o = uint2(round((octEncode(N) * 0.5 + 0.5) * 4095)); oG[px] = uint2(asuint(depth), o.x | (o.y << 12) | (uint(rough * 255 + 0.5) << 24)); }
    if (g.step == 60 && rough >= 0.46 && mT[px].y <= 0 && mT[px].z <= 0 && !lampsReach(worldFromDepth(px, depth))) { oD[px] = oS[px] = oM[px] = 0; return; } // no lamps and no mirror: the sun and the light of the surroundings are not in here
    float4 d = iD[px], s = iS[px]; d.rgb = finite3(expose(d.rgb)); s.rgb = finite3(expose(s.rgb)); const float toNow = g_frame.exposure / g_frame.prevExposure;
    float3 P = worldFromDepth(px, depth); float2 cur = float2(px) + 0.5, jit = 0, prevDiff = cur + mv[px], prevSpec; const float expected = mul(g_frame.prevView, float4(P, 1)).z * -1;
    // The camera is shifted by a part of a pixel every frame. Following that shift would resample the history again and again and wash out all detail, so a pixel averages over its area instead.
    // Only at edges, where the pixel showed another surface in the last frame, the same point is looked up where it was then.
    { int2 t = clamp(int2(prevDiff), 0, size - 1); if (abs(pD[t] - expected) > 0.03 * expected + 0.02 || dot(octDecode(pN[t].xy), N) < 0.85) jit = g_frame.prevJitter - float2(g_frame.jitterX, g_frame.jitterY); } prevDiff += jit; prevSpec = prevDiff;
    float3 m1 = 0, m2 = 0, around = 0; float2 d1 = 0; float hit = 0, hits = 0, same9 = 0; for (int y = -2; y <= 2; y += 2) for (int x = -2; x <= 2; x += 2) { const int2 t = clamp(px + int2(x, y), 0, size - 1); float4 v = iS[t]; float3 c = expose(v.rgb); m1 += c; m2 += c * c; if (v.w > 0) { hit += 1 / v.w; hits++; } if (dot(octDecode(nT[t].xy), N) < 0.8) continue; /* the other wall of a corner has a light of its own */ const float3 e = expose(iD[t].rgb); const float l = luminance(e); around += e; d1 += float2(l, l * l); same9++; }
    m1 /= 9; d1 /= max(same9, 1); around /= max(same9, 1); const float3 varS = max(m2 / 9 - m1 * m1, 0), dev = sqrt(varS); const float nearD = max(d1.y - d1.x * d1.x, 0), nearS = luminance(varS); float maxS = 32;
    float turned = 0; if (hits > 0) { // reflections move with the virtual image behind the surface, the less so the rougher it is. In something round the image is close behind the surface, however far away the thing itself is
        const float3 V = normalize(P - g_frame.cameraPos.xyz); const float round = rough < 0.5 ? curvature(dT, nT, px, size, depth, P, N) : 0, away = hits / hit, image = away / max(1 + 2 * round * away, 0.1); turned = round;
        const float2 still = was(P, cur, size); const float2 moved = cur + mv[px] - still; /* what the thing itself did, without the camera */ const float2 virt = was(P + V * image * (1 - rough) * (sqrt(1 - rough) + rough), cur, size); prevSpec = virt + jit;
        if (rough < 0.35) { // a ball that rolls turns its surface but not its reflections, a mirror that is carried does both: whichever place of the last picture looks most like this one is right
            float best = 1e9; const float2 ways[3] = {virt, virt + moved, cur + mv[px]}; const uint n = dot(moved, moved) > 0.01 ? 3 : 1; for (uint i = 0; i < n && n > 1; i++) { const float2 q = ways[i] + jit; if (any(q < 1) || any(q > float2(size) - 1)) continue; const float3 e = abs(hS.SampleLevel(s_clamp, q / size, 0).rgb * toNow - m1); const float w = max3(e) * (i == 0 ? 0.95 : 1); if (w < best) { best = w; prevSpec = q; } }
        }
    }
    { float a = rough * rough + 0.01, turn = length(cross(normalize(P - g_frame.cameraPos.xyz), normalize(P - g_frame.prevCameraPos.xyz))); maxS = clamp(4 + a / max(turn * (1 + 2 * abs(turned) * depth * 0.25), 1e-5), 4, lerp(rough < 0.1 ? 8 : 16, rough > 0.4 ? g.step : 32, rough)); } // a highlight outlives its history when the view direction turns by more than the lobe
    { const float moved = 1 - dot(octDecode(pN[clamp(int2(prevDiff), 0, size - 1)].xy), N); maxS = lerp(maxS, 1.5, saturate(moved * 500) * saturate(2 - rough * 10) * saturate(mT[px].y * 3)); } // running water: the waves of the last frames are not the waves of now
    float4 accD = 0, accS = 0, accM = 0, nearbyD = 0, nearbyS = 0, nearbyM = 0; float wD = 0, wS = 0, vD = 0, vS = 0;
    if (g_frame.historyValid) for (int k = 0; k < 2; k++) {
        float2 q = (k == 0 ? prevDiff : prevSpec) - 0.5; int2 b = int2(floor(q)); float2 f = q - b; uint good = 0;
        for (int i = 0; i < 4; i++) { int2 o = int2(i & 1, i >> 1), t = b + o; if (any(t < 0) || any(t >= size)) continue; float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y), pd = pD[t]; if (pd <= 0 || abs(pd - expected) > 0.03 * expected + 0.02) continue;
            if (dot(octDecode(pN[t].xy), N) < 0.85) { if (k == 0) { nearbyD += hD[t] * w; nearbyM.xz += hM[t].xz * w; vD += w; } else { nearbyS += hS[t] * w; nearbyM.yw += hM[t].yw * w; vS += w; } continue; }
            good++; if (k == 0) { accD += hD[t] * w; accM.xz += hM[t].xz * w; wD += w; } else { accS += hS[t] * w; accM.yw += hM[t].yw * w; wS += w; } }
        if (good == 4) for (int j = 0; j < 8; j++) { int2 o = j < 4 ? int2(j & 1, j & 2 ? 2 : -1) : int2(j & 2 ? 2 : -1, j & 1), t = b + o; if (any(t < 0) || any(t >= size) || abs(pD[t] - expected) > 0.05 * expected || dot(octDecode(pN[t].xy), N) < 0.85) { good = 0; break; } } // the bicubic taps must not reach over an edge
        if (good == 4) { if (k == 0) accD.rgb = sharpen(hD, q + 0.5, b, size); else accS.rgb = sharpen(hS, q + 0.5, b, size); } }
    // Edges and gaps thinner than a pixel come and go with the shift of the camera. Without a history of their own they take over the light next to them for a few frames: a single ray would show as a coloured dot
    if (wD <= 0.05 && vD > 0.05) { accD = nearbyD; accM.xz = float2(nearbyM.x, min(nearbyM.z, 5 * vD)); wD = vD; d.rgb *= min(1, (4 * luminance(accD.rgb) / wD * toNow + 0.02) / max(luminance(d.rgb), 1e-6)); } if (wS <= 0.05 && vS > 0.05 && rough > 0.35) { accS = nearbyS; accM.yw = float2(nearbyM.y, min(nearbyM.w, 5 * vS)); wS = vS; s.rgb *= min(1, (4 * luminance(accS.rgb) / wS * toNow + 0.02) / max(luminance(s.rgb), 1e-6)); }
    float nD = wD > 0.05 ? min(accM.z / wD + 1, g.step) : 1, nS = wS > 0.05 ? min(accM.w / wS + 1, maxS) : 1;
    accD.rgb *= toNow; accS.rgb *= toNow; accM.xy *= toNow * toNow; float3 hdr = wD > 0.05 ? accD.rgb / wD : d.rgb, hsr = wS > 0.05 ? accS.rgb / wS : s.rgb; const float knownS = wS > 0.05 ? max(accM.y / wS - EXACT * sq(luminance(hsr)), 0) : 0; const float3 room = dev * lerp(1, 3, saturate(rough * 2)) + sqrt(knownS) * saturate(rough * 4 - 0.4), kept = clamp(hsr, m1 - room, m1 + room); { const float t = saturate(max3(abs(kept - hsr)) / max(max3(abs(m1 - hsr)), 1e-6)); hsr = kept; if (t > 0) { accM.y = wS * (sq(luminance(hsr)) + lerp(knownS, min(knownS, nearS), t)); if (rough > 0.35) nS = lerp(nS, min(nS, 4), t); } } // keeps reflections of moving things crisp. Light that only shows up in a few frames needs room, or it would get lost
    { // the same for diffuse light: when a lamp goes out or moves on, its light must not linger. What was known about how much it varies goes with it: otherwise the change itself would count as noise, and the rest of the old light would stay for seconds
        const float l = luminance(hdr), known = wD > 0.05 ? max(accM.x / wD - EXACT * l * l, 0) : 0, spread = 1.5 * sqrt(nearD) + sqrt(known) + 0.1 * d1.x, off = abs(l - d1.x);
        if (off > spread) { const float t = 1 - spread / off; hdr = lerp(hdr, around, t); nD = lerp(nD, min(nD, 4), t); accM.x = wD * (sq(luminance(hdr)) + lerp(known, min(known, nearD), t)); }
    }
    float3 rd = lerp(hdr, d.rgb, 1 / nD), rs = lerp(hsr, s.rgb, 1 / nS); float ld = luminance(d.rgb), ls = luminance(s.rgb); float m2d = lerp(wD > 0.05 ? accM.x / wD : ld * ld, ld * ld, 1 / nD), m2s = lerp(wS > 0.05 ? accM.y / wS : ls * ls, ls * ls, 1 / nS);
    float vd = max(m2d - sq(luminance(rd)), 0), vs = max(m2s - sq(luminance(rs)), 0); vd = max(vd, nearD * saturate(1.5 - nD / 16)); vs = max(vs, nearS * saturate(1.5 - nS / 16)); // a few samples say little about the variance: the neighbours tell more
    vd = min(vd, 60000); vs = min(vs, 60000); if (!isFinite3(rd) || !isFinite3(rs) || !isFinite3(float3(vd, vs, m2d + m2s))) { rd = d.rgb; rs = s.rgb; vd = vs = m2d = m2s = 0; nD = nS = 1; } // one bad value would live in the history for ever
    // Light found by reuse stays the same for many frames, so averaging those frames removes far less noise than their number suggests
    float same = 1; if (g.reservoir != NO_INDEX) { Texture2D<uint4> r = ResourceDescriptorHeap[g.reservoir]; if (r[px].x != NO_INDEX) same = REUSED; }
    oD[px] = float4(max(rd, 0), vd / max(nD / same, 1)); oS[px] = float4(max(rs, 0), vs / max(nS / same, 1)); oM[px] = float4(m2d, m2s, nD, nS);
}
// The first pass uses all of the 5x5 kernel, the wider ones every other sample like the squares of a chessboard. A sample costs three texture reads: depth, normal and roughness share one texel (the guide),
// and the distance to the tangent plane is linear in screen space, so it needs no world position.
[numthreads(8, 8, 1)] void atrous(int2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(px >= size)) return;
    Texture2D<float4> iD = ResourceDescriptorHeap[g.inDiffuse], iS = ResourceDescriptorHeap[g.inSpecular], nT = ResourceDescriptorHeap[g.normal]; Texture2D<uint2> gT = ResourceDescriptorHeap[g.guide]; RWTexture2D<float4> oD = ResourceDescriptorHeap[g.outDiffuse], oS = ResourceDescriptorHeap[g.outSpecular];
    const uint2 c = gT[px]; const float depth = asfloat(c.x); if (depth <= 0) { oD[px] = oS[px] = 0; return; }
    const float4 cD = iD[px], cS = iS[px], n = nT[px]; float4 sD = cD, sS = cS; const float3 N = octDecode(n.xy), G = octDecode(n.zw); const float rough = float(c.y >> 24) / 255, lD = luminance(cD.rgb), lS = luminance(cS.rgb);
    if (cD.a <= 1e-4 * lD * lD + 1e-8 && cS.a <= 1e-4 * lS * lS + 1e-8) { const float k = g.pass == 1 ? 1 / g_frame.exposure : 1; oD[px] = float4(cD.rgb * k, cD.a); oS[px] = float4(cS.rgb * k, cS.a); return; } // nothing to filter: full sun or full shadow
    const float toLog = 1.4427, specR = saturate(rough * 6); // weights are products of e^-x and n^k, summed up as powers of two
    const float3 r0 = primaryRay(pixelUv(px)); const float gc = dot(r0, G), gx = dot(primaryRay(pixelUv(px + int2(1, 0))) - r0, G), gy = dot(primaryRay(pixelUv(px + int2(0, 1))) - r0, G), planeScale = toLog / (depth * g_frame.pixelSpread * g.step * 2 + 1e-4), plane = gc * depth;
    // Surfaces that just came into view have next to no history: bumps in the normal map must not stop the filter there
    Texture2D<float4> mT = ResourceDescriptorHeap[g.outMoments]; const float2 known = saturate((mT[px].zw - 1) / 8); const float powD = lerp(4, 32, known.x), powS = lerp(256, 32, rough) * lerp(0.15, 1, known.y);
    static const float K[3] = {0.375, 0.25, 0.0625}; const int jitter = g.step > 2 ? int(pcg(px.x + pcg(px.y + g_frame.frameIndex * 7 + g.step)) & 1) : 0; const bool sparse = g.step > 1; float wd = 1, ws = 1;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        if ((x == 0 && y == 0) || (sparse && ((x + y + firstbithigh(g.step)) & 1))) continue; const int2 o = int2(x, y) * int(g.step) + jitter * int2(x > 0 ? 1 : -1, y > 0 ? 1 : -1), q = px + o; const uint2 e = gT[q]; const float qd = asfloat(e.x); if (qd <= 0 || any(q < 0)) continue; // texels outside read as 0
        const float w = K[abs(x)] * K[abs(y)] * (sparse ? 14.2 : 7.1), off = abs((gc + gx * o.x + gy * o.y) * qd - plane) * planeScale, nn = log2(max(dot(octDecode(float2(e.y & 4095, (e.y >> 12) & 4095) / 2047.5 - 1), N), 1e-4)); const float4 qD = iD[q], qS = iS[q]; const float mD = luminance(qD.rgb), mS = luminance(qS.rgb); // both estimates are uncertain: the test is symmetric, otherwise light would get lost
        const float a = w * exp2(powD * min(nn, 0) - off - toLog * abs(mD - lD) / (2 * sqrt(cD.a + qD.a) + 0.015 * (lD + mD) + 0.002)), b = w * exp2(powS * min(nn, 0) - off - toLog * abs(mS - lS) / (2 * sqrt(cS.a + qS.a) + 0.01 * (lS + mS) + 0.001)) * specR * saturate(1 - abs(float(e.y >> 24) / 255 - rough) * 8);
        sD.rgb += qD.rgb * a; sD.a += qD.a * a * a; wd += a; sS.rgb += qS.rgb * b; sS.a += qS.a * b * b; ws += b;
    }
    sD.rgb /= wd; sD.a /= wd * wd; sS.rgb /= ws; sS.a /= ws * ws;
    if (g.pass == 1) { sD.rgb /= g_frame.exposure; sS.rgb /= g_frame.exposure; } oD[px] = sD; oS[px] = sS;
}
