// Remodulates lighting, adds emission, sky and fog. Also writes the guide buffers for DLSS Ray Reconstruction.
#include "include/brdf.hlsl"
#include "include/sky.hlsl"
struct Push { uint albedo, normal, material, emissive, depth, diffuse, specular, output; uint guideDiffuse, guideSpecular, guideNormal, debugView; uint guideHit, filterGuide, glass, gatherD, gatherS, sun; uint lampA, lampB, lightA, lightB; };
ConstantBuffer<Push> g : register(b0);
[numthreads(8, 8, 1)] void main(uint2 px : SV_DispatchThreadID) {
    if (px.x >= uint(g_frame.renderW) || px.y >= uint(g_frame.renderH)) return;
    Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; RWTexture2D<float4> o = ResourceDescriptorHeap[g.output]; float depth = dT[px]; float3 ray = primaryRay(pixelUv(px)), dir = normalize(ray), c, da = 0, sa = 0, N = -dir; float rough = 1;
    if (depth <= 0) c = skyBackground(dir);
    else {
        Texture2D<float4> aT = ResourceDescriptorHeap[g.albedo], nT = ResourceDescriptorHeap[g.normal], mT = ResourceDescriptorHeap[g.material], D = ResourceDescriptorHeap[g.diffuse], S = ResourceDescriptorHeap[g.specular]; Texture2D<float3> eT = ResourceDescriptorHeap[g.emissive];
        float4 a = aT[px], m = mT[px]; float3 base = a.rgb * a.rgb; N = octDecode(nT[px].xy); rough = m.x; float ior, leaf; unpackIor(m.w, m.y, ior, leaf); float3 f0 = lerp(sq((ior - 1) / (ior + 1)).xxx, base, a.a);
        da = base * (1 - a.a) * (1 - m.y); sa = lerp(max(specularAlbedo(f0, max(dot(N, -dir), 1e-3), max(m.x, 0.02)), 0.02), 1, m.y); float3 dl = D[px].rgb, sl = S[px].rgb, shareD = 0, shareS = 0; const bool lamps = g.lampA != NO_INDEX; if (lamps) { Texture2D<float4> A = ResourceDescriptorHeap[g.lampA], B = ResourceDescriptorHeap[g.lampB]; shareD = A[px].rgb; shareS = B[px].rgb; }
        if (g.filterGuide != NO_INDEX) { // the denoiser works on fixed pixels; this pixel was looked at through a point beside its centre
            Texture2D<uint2> gT = ResourceDescriptorHeap[g.filterGuide]; const float2 q = float2(px) - float2(g_frame.jitterX, g_frame.jitterY); const int2 b = int2(floor(q)); const float2 f = q - b; float w = 0.02; dl *= w; sl *= w; shareD *= w; shareS *= w;
            for (int i = 0; i < 4; i++) { const int2 k = int2(i & 1, i >> 1), t = b + k; if (any(t < 0)) continue; const uint2 e = gT[t]; const float d = asfloat(e.x), v = (k.x ? f.x : 1 - f.x) * (k.y ? f.y : 1 - f.y) * step(abs(d - depth), 0.02 * depth) * pow(saturate(dot(octDecode(float2(e.y & 4095, (e.y >> 12) & 4095) / 2047.5 - 1), N)), 64); dl += D[t].rgb * v; sl += S[t].rgb * v; if (lamps) { Texture2D<float4> A = ResourceDescriptorHeap[g.lampA], B = ResourceDescriptorHeap[g.lampB]; shareD += A[t].rgb * v; shareS += B[t].rgb * v; } w += v; }
            dl /= w; sl /= w; shareD /= w; shareS /= w;
        }
        if (lamps) { Texture2D<float4> A = ResourceDescriptorHeap[g.lightA], B = ResourceDescriptorHeap[g.lightB]; dl += A[px].rgb * shareD; sl += B[px].rgb * shareS / sa; } // what the lamps would do here and how much of it arrives, see lamps.hlsl
        if (g.gatherD != NO_INDEX) { // what the probes saw; surfaces smoother than 0.45 have reflections of their own
            Texture2D<float4> gD = ResourceDescriptorHeap[g.gatherD], gS = ResourceDescriptorHeap[g.gatherS]; dl += gD[px].rgb / g_frame.exposure * saturate(1 - luminance(sa)) * (1 - 0.04 * m.z); if (g.gatherS != NO_INDEX && m.y <= 0) sl += gS[px].rgb / g_frame.exposure * (1 - ownMirror(px, m.x)) * (1 - 0.04 * m.z);
        }
        { // the sun, for exactly this point: only its shadow went through a filter
            Texture2D<float2> sT = ResourceDescriptorHeap[g.sun]; const float lit = sT[px].x; if (lit > 0 && max3(g_frame.sunColor.rgb) > 0) { Surface s; s.position = 0; s.normal = N; s.geoNormal = octDecode(nT[px].zw); s.baseColor = base; s.metallic = a.a; s.roughness = max(m.x, 0.02); s.transmission = m.y; s.clearcoat = m.z; s.clearcoatRoughness = 0.05; s.ior = ior; s.translucency = leaf; s.emissive = 0; s.alpha = 1; s.attenuation = 0; s.flags = 0; s.frontFace = true;
                const BrdfEval b = evalBrdf(s, -dir, g_frame.sunDirection.xyz); dl += b.diffuse * g_frame.sunColor.rgb * lit; sl += min(b.specular * g_frame.sunColor.rgb, 500) * lit / sa; }
        }
        c = eT[px] + dl * da + sl * sa;
        switch (g.debugView) { case 1: c = base / g_frame.exposure; break; case 2: c = (N * 0.5 + 0.5) / g_frame.exposure; break; case 3: c = rough / g_frame.exposure; break; case 4: c = a.a / g_frame.exposure; break; case 5: c = dl; break; case 6: c = sl * sa; break; case 7: c = frac(depth) / g_frame.exposure; break; default: { bool covered = false; if (g.glass != NO_INDEX) { Texture2D<uint> t = ResourceDescriptorHeap[g.glass]; covered = t[px] != 0; } if (!covered) c = applyFog(c, dir, depth * length(ray)); } } // the pass for water and glass adds the fog in front of them
    }
    o[px] = float4(min(finite3(c) * g_frame.exposure, 60000), 1);
    if (g.guideDiffuse != NO_INDEX) { // DLSS Ray Reconstruction inputs; sky defaults follow the integration guide
        RWTexture2D<float4> gd = ResourceDescriptorHeap[g.guideDiffuse], gs = ResourceDescriptorHeap[g.guideSpecular], gn = ResourceDescriptorHeap[g.guideNormal]; RWTexture2D<float> gh = ResourceDescriptorHeap[g.guideHit];
        if (depth <= 0) { gd[px] = 0.5; gs[px] = 0; gn[px] = 0; gh[px] = 65504; }
        else { Texture2D<float4> S2 = ResourceDescriptorHeap[g.specular]; float h = S2[px].w; gd[px] = float4(da, 1); gs[px] = float4(sa, 1); gn[px] = float4(N, rough); gh[px] = h > 0 ? h : 65504; }
    }
}
