// The light of the lamps, in two halves that never mix: how bright every lamp would be if nothing stood in its way is computed exactly, without any chance in it, and rays only answer how much of that arrives.
// Only this share (0 to 1) goes through a filter. On a wall in the open it is exactly 1 and in full shadow exactly 0, in every picture: there is no noise that could become a blotch, also not where the camera has
// just turned to. What is left to filter are the soft edges of shadows. Grain, bumps and highlights are in the exact half and stay sharp, and a lamp that moves or flickers drags nothing behind it.
// trace -> steady (a few frames together) -> blur (three times). passes/compose.hlsl puts both halves together
#include "include/light.hlsl"
struct Push { uint albedo, normal, material, depth, motion, prevDepth, prevNormal, nearest; uint tiles, inA, inB, outA, outB, lightA, lightB, histA; uint histB, step, pad0, pad1; };
ConstantBuffer<Push> g : register(b0);
#define MOST 16u    // so many lamps are all looked at, with more of them the 32 strongest of a tile
#define OWN 4u      // lamps with a shadow ray of their own; one more ray goes to one of the others
#define LONGEST 32.0
#define FLOOR (0.01 / g_frame.exposure)
float ign(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }
bool isRound(Light L) { return L.type != LIGHT_MESH || L.shape; } // its light can be computed without looking at its triangles
// A lamp that is partly below the horizon of the surface: c = cosine to its middle, w = sine of half its angular size
float wrap(float c, float w) { return c >= w ? c : sq(w + max(c, -w)) / max(4 * w, 1e-6); }
// Edge of a polygon on the unit sphere, for the exact light of a rectangle (Lambert's formula, the angle over its sine as in Heitz et al. 2016)
float3 edge(float3 a, float3 b) { const float x = dot(a, b), y = abs(x), v = (0.8543985 + (0.4965155 + 0.0145206 * y) * y) / (3.4175940 + (4.1616724 + y) * y); return cross(a, b) * (x > 0 ? v : 0.5 * rsqrt(max(1 - x * x, 1e-7)) - v); }
// q = the middle of a rectangle, t and b = its half edges, n = where it shines. Adds its light to F, and finds the point of it that the surface mirrors
void face(float3 q, float3 t, float3 b, float3 n, float3 R, inout float3 F, inout float3 aim, inout float2 wide, inout float best) {
    const float3 p0 = normalize(q - t - b), p1 = normalize(q + t - b), p2 = normalize(q + t + b), p3 = normalize(q - t + b); F += edge(p0, p1) + edge(p1, p2) + edge(p2, p3) + edge(p3, p0);
    const float dist = length(q), rd = dot(R, n); const float3 h = R * (rd < -1e-3 ? min(dot(q, n) / rd, 100 * dist) : 100 * dist) - q, a = q + t * clamp(dot(h, t) / max(dot(t, t), 1e-9), -1, 1) + b * clamp(dot(h, b) / max(dot(b, b), 1e-9), -1, 1); const float c = dot(normalize(a), R); if (c > best) { best = c; aim = a; wide = float2(length(t), length(b)) / dist; }
}
void axes(Light L, out float3 t, out float3 b) { t = octDecode(unpackSnorm16x2(L.extra)); b = cross(float3(L.dx, L.dy, L.dz), t); }

// Light on the surface if nothing was in the way: d without the albedo, sp = the highlight
void lampLight(Surface s, float3 v, Light L, float3 specA, out float3 d, out float3 sp) {
    d = sp = 0; const float3 to = float3(L.px, L.py, L.pz) - s.position, D = float3(L.dx, L.dy, L.dz), R = reflect(-v, s.normal); const float d2 = max(dot(to, to), 1e-6), dist = sqrt(d2); float3 E, l = to / dist, aim; float2 wide; float w; // aim: the point of the lamp that the surface mirrors
    const bool rect = L.type == LIGHT_RECT; if (rect || (L.type == LIGHT_MESH && L.shape >= SHAPE_BOX)) {
        float3 F = 0, q, t, b; float best = -2; aim = to; wide = 0; if (rect && dot(to, D) >= 0) return; for (uint k = 0; k < (rect ? 1 : 3); k++) { if (rect) { axes(L, t, b); t *= L.cosInner; b *= L.cosOuter; q = to; } else if (!boxFace(L, to, k, q, t, b)) continue; face(q, t, b, rect ? D : normalize(cross(t, b)), R, F, aim, wide, best); }
        const float part = length(F); if (part < 1e-9) return; l = F / part; if (dot(l, to) < 0) l = -l; E = (rect ? float3(L.cr, L.cg, L.cb) / max(4 * L.cosInner * L.cosOuter, 1e-8) : boxRadiance(L)) * (PI * part); w = sqrt(saturate(part));
    } else {
        const bool mesh = L.type == LIGHT_MESH; const float r = L.radius; E = (mesh ? float3(L.dy, L.dz, L.cosOuter) / max(d2, r * r) : float3(L.cr, L.cg, L.cb) / max(d2, r * r * 0.25 + 1e-4)); if (L.type == LIGHT_SPOT) E *= sq(saturate((-dot(l, D) - L.cosOuter) / max(L.cosInner - L.cosOuter, 1e-4)));
        wide = saturate(r / dist); w = wide.x; const float3 c = R * dot(to, R) - to; aim = to + c * saturate(r / max(length(c), 1e-6));
    }
    if (L.type != LIGHT_MESH) E *= sq(saturate(1 - sq(d2 / sq(max(L.range, 1e-3))))); if (max3(E) <= 0) return;
    const float gl = dot(s.geoNormal, l); if (s.translucency > 0 && gl < 0) { d = E * (INV_PI * -gl * s.translucency) * float3(1.25, 1.15, 0.4); return; } /* a leaf with the light behind it, see evalBrdf */ const float up = saturate(1 + gl / max(w, 1e-3)); if (up <= 0) return;
    d = E * (INV_PI * wrap(dot(s.normal, l), w) * up * saturate(1 - luminance(specA))); const float3 h0 = normalize(aim); const float nl = dot(s.normal, h0); if (nl <= 0) return; const float nv = max(dot(s.normal, v), 1e-4); const float3 h = normalize(v + h0); const float nh = saturate(dot(s.normal, h)), vh = saturate(dot(v, h)), a = max(sq(s.roughness), 0.002), a2 = a * a; const float3 f0 = s.f0();
    // The highlight of the nearest point stands for the whole lamp and gets darker by as much as the lamp makes it wider (Karis 2013)
    if (L.type != LIGHT_MESH || s.roughness >= LIGHT_RAY_ROUGHNESS) { const float2 k = a / min(a + 0.5 * wide, 1); sp = E * fresnel(f0, vh) * energyCompensation(f0, nv, s.roughness) * (ggxD(nh, a2) * ggxVis(nv, nl, a2) * nl * min(k.x, 1) * min(k.y, 1) * up); }
    if (s.clearcoat > 0) { const float ca = max(sq(s.clearcoatRoughness), 0.002), Fc = fresnel(0.04, vh).x * s.clearcoat; const float2 k = ca / min(ca + 0.5 * wide, 1); sp *= 1 - Fc; d *= 1 - Fc; if (L.type != LIGHT_MESH) sp += E * (Fc * ggxD(nh, ca * ca) * ggxVis(nv, nl, ca * ca) * nl * k.x * k.y * up); }
}
// A point of the lamp for a shadow ray. The mirror image of the point is taken where the first one is below the horizon
void lampPoint(Light L, float3 from, float3 gn, float2 u, out float3 dir, out float dist) {
    const float3 P = float3(L.px, L.py, L.pz); if (L.type == LIGHT_MESH && L.shape >= SHAPE_BOX) { float3 d; boxPoint(L, P - from, gn, u, d); const float a = length(d); dir = d / max(a, 1e-6); dist = max(a * 0.999 - 0.002, 0); return; }
    float3 off, t, b; if (L.type == LIGHT_RECT) { axes(L, t, b); off = t * ((u.x * 2 - 1) * L.cosInner) + b * ((u.y * 2 - 1) * L.cosOuter); } else { basis(normalize(from - P + 1e-6), t, b); const float2 k = diskSample(u) * L.radius; off = t * k.x + b * k.y; }
    float3 to = P + off - from; if (dot(to, gn) <= 0) to = P - off - from; const float a = length(to); dir = to / max(a, 1e-6); dist = a * 0.999; if (L.type == LIGHT_MESH) { const float3 m = P - from; const float c = dot(m, dir), h = c * c - dot(m, m) + sq(L.radius); if (h > 0) dist = clamp(c - sqrt(h) - 0.002, 0, dist); } /* the bulb itself is not in its own way: the ray ends where the ball around it begins */
}
Surface loadSurface(uint2 px, float depth) { // from the G-buffer
    Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material]; const float4 a = aT[px], n = nT[px], m = mT[px];
    Surface s; s.position = worldFromDepth(px, depth); s.normal = octDecode(n.xy); s.geoNormal = octDecode(n.zw); s.baseColor = a.rgb * a.rgb; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; unpackIor(m.w, m.y, s.ior, s.translucency); s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true; return s;
}
// outA, outB: the share of the light that arrives, for matt light and highlights; A.w = -1: no lamp shines here. lightA, lightB: the light itself
[numthreads(8, 8, 1)] void trace(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA], oB = ResourceDescriptorHeap[g.outB], lA = ResourceDescriptorHeap[g.lightA], lB = ResourceDescriptorHeap[g.lightB]; const float depth = dT[px];
    if (depth <= 0 || !lampsReach(worldFromDepth(px, depth))) { oA[px] = float4(0, 0, 0, -1); oB[px] = 0; lA[px] = 0; lB[px] = 0; return; }
    const Surface s = loadSurface(px, depth); const float3 v = normalize(g_frame.cameraPos.xyz - s.position), specA = specularAlbedo(s.f0(), max(dot(s.normal, v), 1e-4), s.roughness), albedo = s.diffuseAlbedo(); const float f0 = max3(s.f0()), alpha = sq(s.roughness); Rng rng = makeRng(px, g_frame.frameIndex, 0);
    // All lamps that matter, exactly. The strongest ones get a ray of their own, one of the others is drawn by its strength
    const bool all = g_frame.lightCount <= MOST; StructuredBuffer<uint4> nearT = ResourceDescriptorHeap[g.nearest]; const uint slot = (px.y / 16 * lightTilesX() + px.x / 16) * LIGHT_TILE_SLOTS, count = all ? g_frame.lightCount : LAMPS_LISTED; uint id[OWN + 1], i, k; uint4 listed[LAMPS_LISTED / 4]; float weight[OWN + 1]; float3 dd[OWN + 1], ss[OWN + 1]; for (k = 0; k <= OWN; k++) { id[k] = NO_INDEX; weight[k] = 0; dd[k] = ss[k] = 0; } for (k = 0; k < LAMPS_LISTED / 4; k++) listed[k] = all ? NO_INDEX : nearT[slot + k];
    float3 sumD = 0, sumS = 0; float rest = 0, total = 0, xi = rng.white(); bool others = !all && (g_frame.shapedLights > 0 || listed[LAMPS_LISTED / 4 - 1].w != NO_INDEX); /* is there any light here that this loop does not find? */
    for (i = 0; i < count; i++) {
        uint n = i; if (!all) { n = listed[i >> 2][i & 3]; if (n == NO_INDEX) break; } const Light L = loadLight(n); if (!lightMatters(L, s.position, s.normal, v, f0, alpha)) continue;
        if (!isRound(L)) { others = true; const float3 to = float3(L.px, L.py, L.pz) - s.position; const float d2 = dot(to, to); sumD += float3(L.dy, L.dz, L.cosOuter) * (INV_PI * saturate(0.6 + 0.4 * dot(s.normal, to) * rsqrt(max(d2, 1e-6))) / (d2 + sq(L.radius) + 1e-4)); continue; } // about as bright as it will be: what the noisy share is measured against
        float3 d, sp; lampLight(s, v, L, specA, d, sp); sumD += d; sumS += sp; float w = luminance(d * albedo + sp); if (w <= 0) continue; total += w;
        for (k = 0; k < OWN; k++) if (w > weight[k]) { const float w1 = weight[k]; const uint n1 = id[k]; const float3 d1 = dd[k], s1 = ss[k]; weight[k] = w; id[k] = n; dd[k] = d; ss[k] = sp; w = w1; n = n1; d = d1; sp = s1; } // the weaker one moves on
        if (w > 0) { rest += w; const float a = w / rest; if (xi < a) { xi /= a; id[OWN] = n; weight[OWN] = w; dd[OWN] = d; ss[OWN] = sp; } else xi = (xi - a) / max(1 - a, 1e-6); }
    }
    for (k = 1; k < OWN; k++) if (weight[k] > 0 && weight[k] < 0.02 * total) { const float w = weight[k]; rest += w; const float a = w / rest; if (xi < a) { xi /= a; id[OWN] = id[k]; weight[OWN] = w; dd[OWN] = dd[k]; ss[OWN] = ss[k]; } else xi = (xi - a) / max(1 - a, 1e-6); weight[k] = 0; } // not worth a ray of their own
    if (weight[OWN] > 0) { const float f = rest / weight[OWN]; dd[OWN] *= f; ss[OWN] *= f; }
    bool young = !g_frame.historyValid; if (!young) { Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; Texture2D<float> pD = ResourceDescriptorHeap[g.prevDepth]; const int2 q = int2(floor(float2(px) + 0.5 + mv[px])); const float expected = lastDepth(px, s.position); young = any(q < 0) || q.x >= int(g_frame.renderW) || q.y >= int(g_frame.renderH) || abs(pD[q] - expected) > 0.03 * expected + 0.02; } // not in the last picture: more rays make up for the missing memory
    const uint times = young ? 4 : 1, kinds = OWN + 1 + (others ? 1 : 0); const float2 u0 = frac(float2(ign(px), ign(float2(px.yx) + 47.7)) + float(g_frame.frameIndex & 1023) * float2(0.75487766625, 0.56984029100)); /* both numbers have to go their own way from frame to frame: with the same step in both a pixel sees a line across the lamp instead of all of it, and soft edges get teeth */ const float3 o = offsetRay(s.position, s.geoNormal), back = offsetRay(s.position, -s.geoNormal); float3 shareD = 0, shareS = 0; g_veiled = true; uint state = 0; // 1: something arrived, 2: something did not
    [loop] for (i = 0; i < kinds * times; i++) { // one place in the code for all rays
        k = i % kinds; const uint turn = i / kinds; float3 dir = s.normal, d = 0, sp = 0; float dist = 0;
        if (k <= OWN) { if (weight[k] <= 0) continue; const Light L = loadLight(id[k]); lampPoint(L, s.position, s.translucency > 0 ? 0 : s.geoNormal, frac(u0 + float2(0.61803398875, 0.41421356237) * float(k + turn * kinds)), dir, dist); d = dd[k]; sp = ss[k]; if (s.translucency <= 0 && dot(dir, s.geoNormal) <= 0) { state |= 2; continue; } }
        else { // large glowing things, whose light comes from many triangles, and lamps beyond those of the list
            float sum = 0; for (uint c = 0; c < 4; c++) { const LightPick p = pickTileLight(g.tiles, px, rng); if (isRound(p.L)) { bool known = all; for (uint j = 0; j < LAMPS_LISTED / 4; j++) known = known || any(listed[j] == p.light); if (known) continue; } if (!lightMatters(p.L, s.position, s.normal, v, f0, alpha)) continue;
                const LightSample l = sampleLight(p.L, p.prim, s.position, float2(rng.white(), rng.white())); const BrdfEval b = evalBrdf(s, v, l.dir, p.L.type == LIGHT_MESH); const float3 e = l.irradiance * p.invPdf / 4; const float w = luminance((b.diffuse * albedo + b.specular) * e); if (w <= 0) continue; sum += w; if (rng.white() * sum < w) { d = b.diffuse * e / w; sp = b.specular * e / w; dir = l.dir; dist = l.dist * 0.999; } }
            d *= sum; sp *= sum; if (sum <= 0) continue;
        }
        if (!traceShadow(dot(dir, s.geoNormal) < 0 ? back : o, dir, dist, rng.white(), RAYMASK_SHADOW | RAYMASK_FINE)) { shareD += d * g_veil; shareS += sp * g_veil; state |= g_veil == 1 ? 1 : 3; } else state |= 2;
    }
    if (state == 1 && !others) { shareD = sumD * times; shareS = sumS * times; } // which of the weak lamps was drawn makes no difference then
    sumD += FLOOR; sumS += FLOOR; oA[px] = float4(min(shareD / (sumD * times), 60), 0); oB[px] = float4(min(shareS / (sumS * times), 60), 0); lA[px] = float4(toHalf(sumD), 0); lB[px] = float4(toHalf(sumS * min(1, 500 / max(luminance(sumS) * g_frame.exposure, 1e-6))), 0);
}

// Several frames together. What was there before has to lie within what the surroundings show now: where nothing is in doubt the first picture is already right, and a shadow that moves on leaves nothing behind.
// A.w = how much the share still jumps from frame to frame (the noise), B.w = number of frames
float middle(float3 c) { return (c.r + c.g + c.b) / 3; }
[numthreads(8, 8, 1)] void steady(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(int2(px) >= size)) return; Texture2D<float4> iA = ResourceDescriptorHeap[g.inA], iB = ResourceDescriptorHeap[g.inB], hA = ResourceDescriptorHeap[g.histA], hB = ResourceDescriptorHeap[g.histB], nT = ResourceDescriptorHeap[g.normal], pN = ResourceDescriptorHeap[g.prevNormal]; RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA], oB = ResourceDescriptorHeap[g.outB];
    const float4 a = iA[px], b = iB[px]; if (a.w < 0) { oA[px] = 0; oB[px] = 0; return; } Texture2D<float> dT = ResourceDescriptorHeap[g.depth], pD = ResourceDescriptorHeap[g.prevDepth]; Texture2D<float2> mv = ResourceDescriptorHeap[g.motion]; const float depth = dT[px]; const float3 G = octDecode(nT[px].zw);
    float3 mA = 0, mB = 0, vA = 0, vB = 0; float n = 0; for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) { if ((x ^ y) & 1) continue; const int2 q = clamp(int2(px) + int2(x, y), 0, size - 1); const float4 e = iA[q]; if (e.w < 0 || abs(dT[q] - depth) > 0.03 * depth || dot(octDecode(nT[q].zw), G) < 0.8) continue; const float3 f = iB[q].rgb; mA += e.rgb; vA += e.rgb * e.rgb; mB += f; vB += f * f; n++; }
    mA /= max(n, 1); mB /= max(n, 1); vA = max(vA / max(n, 1) - mA * mA, 0); vB = max(vB / max(n, 1) - mB * mB, 0); if (n < 1) { mA = a.rgb; mB = b.rgb; }
    const float3 P = worldFromDepth(px, depth); const float expected = lastDepth(px, P); const float2 q0 = float2(px) + mv[px]; const int2 c = int2(floor(q0)); const float2 f = q0 - c; float4 A = 0, B = 0; float w = 0; uint good = 0;
    if (g_frame.historyValid) for (int i = 0; i < 4; i++) { const int2 k = int2(i & 1, i >> 1), t = c + k; if (any(t < 0) || any(t >= size) || abs(pD[t] - expected) > 0.03 * expected + 0.02 || dot(octDecode(pN[t].zw), G) < 0.8) continue; const float4 e = hB[t]; if (e.w <= 0) continue; const float u = (k.x ? f.x : 1 - f.x) * (k.y ? f.y : 1 - f.y); A += hA[t] * u; B += e * u; w += u; good++; }
    if (w < 0.05) { oA[px] = float4(a.rgb, min(dot(vA, 1.0 / 3), 60)); oB[px] = float4(b.rgb, 1); return; } A /= w; B /= w;
    if (good == 4) { const float2 at = (q0 + 0.5) / size; const float4 r0 = hA[c], r1 = hA[c + int2(1, 0)], r2 = hA[c + int2(0, 1)], r3 = hA[c + int2(1, 1)]; A.rgb = clamp(catmullRom(hA, at, size), min(min(r0, r1), min(r2, r3)).rgb, max(max(r0, r1), max(r2, r3)).rgb); } // sharper, but never beyond what is around
    const float3 roomA = 1.5 * sqrt(vA) + 0.02, roomB = 1.5 * sqrt(vB) + 0.02, wasA = A.rgb; A.rgb = clamp(A.rgb, mA - roomA, mA + roomA); B.rgb = clamp(B.rgb, mB - roomB, mB + roomB); const float off = max3(abs(A.rgb - wasA)); float most = LONGEST; if (g_frame.lightSpeed > 0 && distance(P, g_frame.lightMoved.xyz) < g_frame.lightMoved.w) most = lerp(most, 6, g_frame.lightSpeed);
    const float frames = min(lerp(B.w, min(B.w, 3), saturate(off * 8)) + 1, most), jump = sq(middle(a.rgb) - middle(A.rgb)), noise = lerp(A.w, jump, 1 / min(frames, 12)); oA[px] = float4(lerp(A.rgb, a.rgb, 1 / frames), min(frames < 4 ? max(noise, dot(vA, 1.0 / 3)) : noise, 60)); oB[px] = float4(lerp(B.rgb, b.rgb, 1 / frames), frames);
}

// Only where the share is not certain yet: soft edges. Bumps of the surface do not matter here, they are in the exact half
[numthreads(8, 8, 1)] void blur(uint2 px : SV_DispatchThreadID) {
    const int2 size = int2(g_frame.renderW, g_frame.renderH); if (any(int2(px) >= size)) return; Texture2D<float4> iA = ResourceDescriptorHeap[g.inA], iB = ResourceDescriptorHeap[g.inB], nT = ResourceDescriptorHeap[g.normal]; RWTexture2D<float4> oA = ResourceDescriptorHeap[g.outA], oB = ResourceDescriptorHeap[g.outB]; Texture2D<float> dT = ResourceDescriptorHeap[g.depth];
    float4 a = iA[px], b = iB[px]; const bool first = g.step == 1, sparse = !first || b.w > 8; /* half of the places do when many frames are in it already */ if (b.w <= 0) { oA[px] = 0; oB[px] = 0; return; } if (first) a.w /= b.w; if (a.w < 1e-5) { oA[px] = a; oB[px] = b; return; }
    const float depth = dT[px]; const float3 G = octDecode(nT[px].zw), r0 = primaryRay(pixelUv(px)); const float gc = dot(r0, G), gx = dot(primaryRay(pixelUv(px + uint2(1, 0))) - r0, G), gy = dot(primaryRay(pixelUv(px + uint2(0, 1))) - r0, G), plane = gc * depth, thick = 1 / (depth * g_frame.pixelSpread * g.step * 2 + 1e-4);
    static const float K[3] = {1, 0.6667, 0.1667}; float4 sA = a, sB = b; float w = 1, w2 = 1; const float mA = middle(a.rgb), mB = middle(b.rgb); const int shift = first ? 0 : int(pcg(px.x + pcg(px.y + g_frame.frameIndex * 7 + g.step)) & 1);
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        if ((!x && !y) || (sparse && ((x + y) & 1))) continue; const int2 o = int2(x, y) * int(g.step) + shift * int2(sign(x), sign(y)), q = int2(px) + o; if (any(q < 0) || any(q >= size)) continue; float4 e = iA[q]; const float4 f = iB[q]; const float z = dT[q]; if (f.w <= 0 || z <= 0) continue; if (first) e.w /= f.w;
        const float u = K[abs(x)] * K[abs(y)] * pow(saturate(dot(octDecode(nT[q].zw), G)), 8) * exp2(-1.44 * (abs((gc + gx * o.x + gy * o.y) * z - plane) * thick + abs(middle(e.rgb) - mA) / (2.5 * sqrt(a.w + e.w) + 0.01) + abs(middle(f.rgb) - mB) / (4 * sqrt(a.w + e.w) + 0.02))); sA.rgb += e.rgb * u; sB.rgb += f.rgb * u; sA.w += e.w * u * u; w += u;
    }
    oA[px] = float4(sA.rgb / w, sA.w / (w * w)); oB[px] = float4(sB.rgb / w, b.w);
}
