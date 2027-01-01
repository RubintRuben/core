// Rays for light that is kept, see include/pieces.hlsl
#ifndef CORE_STORED_HLSL
#define CORE_STORED_HLSL
static bool g_insideOf; // it began inside of something closed
static bool g_untested; // it begins where nobody has looked yet, perhaps inside of a wall: what it finds there is not worth a piece
static float3 g_hitAt, g_hitN; static uint g_hitPiece; // what the last of these rays has met, number + 1
// How far it is to something that light does not come around: grass and leaves are no wall. reach + 1: nothing there
float wallAt(float3 o, float3 d, float reach) {
    float t = 0; for (uint i = 0; i < 4; i++) { const Hit h = traceClosest(o + d * t, d, reach - t, 0.5, RAYMASK_STILL); if (!h.valid) break; float3 n, through; uint flags; hitPlace(h.instance, h.geometry, h.prim, d, n, flags, through); t += h.t; if (any(n != 0)) return t; t += 0.002; if (t >= reach) break; } return reach + 1;
}
// What a ray sees, out of what the surfaces know about themselves. Places nobody knows yet are added and lit by lamps and sun only: a round later they know more
float3 storedRay(StoredInfo s, float3 o, float3 d, inout Rng rng, out float far) {
    g_stored = true; g_hitPiece = 0; g_hitN = 0; g_insideOf = false; float3 T = 1; far = 1000; RWStructuredBuffer<PieceBits> li = ResourceDescriptorHeap[s.light]; float cone = 0; for (uint i = 0; i < 6; i++) {
        const Hit h = traceClosest(o, d, FLT_BIG, rng.white(), RAYMASK_STILL); if (!h.valid) return T * skyRadiance(d, 3); const float3 hit = o + d * h.t; if (!i) far = h.t; cone += h.t * 0.1; float3 n, through; uint flags; hitPlace(h.instance, h.geometry, h.prim, d, n, flags, through); if (!i) { g_insideOf = g_behind && h.t < 1; if (g_insideOf) return 0; /* the back of the outer wall lies in the sun */ } const float3 at = openSide(hit, n, -d, 0.002); g_hitAt = hit; g_hitN = n;
        if (max3(through) > 0) { T *= through; o = offsetRay(hit, -n); continue; } const bool solid = !(flags & (MAT_TRANSMISSIVE | MAT_UNLIT)) && any(n != 0);
        if (solid) { const uint face = cacheFace(n); const float f1 = sizeOfPiece(s, at, true), c1 = sizeOfPiece(s, at, false); { const uint id = pieceFor(s, at, face, true, f1); if (id) { const Piece q = unpackPiece(li[id - 1]); if (q.n >= 40 && q.n < PIECE_DEAD && !waits(s, id - 1)) { g_hitPiece = id; return T * pieceShine(q, n); } } }
            const uint id = pieceFor(s, at, face, false, c1); if (id) { g_hitPiece = id; const Piece q = unpackPiece(li[id - 1]); if (q.n >= 1 && q.n < PIECE_DEAD) return T * pieceShine(q, n); if (q.n >= PIECE_DEAD && !g_insideOf && !g_untested) pieceAdd(s, at, n, false); } else if (!g_insideOf && !g_untested && distance(at, g_frame.cameraPos.xyz) < 120) pieceAdd(s, at, n, false); }
        const Surface u = surfaceFromHit(h.instance, h.geometry, h.prim, h.bary, d, cone); if (u.flags & MAT_UNLIT) return T * (u.baseColor + u.emissive); float3 sun; const float3 e = directIrradiance(u.position, u.normal, u.geoNormal, rng, false, sun);
        float3 sky = 0; { const float3 up = toWorld(cosineSample(rng.next2()), u.normal); if (!traceClosest(offsetRay(u.position, u.geoNormal), up, FLT_BIG, 0.5, RAYMASK_STILL).valid) sky = solid ? skyRadiance(up, 3) : ambientLight(u.normal, 0.5); /* between leaves half of the sky is hidden */ }
        return T * ((u.diffuseAlbedo() + specularAlbedo(u.f0(), 0.5, u.roughness)) * (e + sun + sky) + hitEmission(u, false));
    } return 0;
}
#endif
