// Leaves and grass: moves in the wind, every plant has its own shade, lit softly like something light shines through.
//! shared
//! color tint 1,1,1
//! color dry 1.5,1.15,0.5 colour of the driest plants, times tint
//! float dryness 0.5 0..1
//! float wind 1 0..5
//! float stiffness 1 0.05..50 metres of height that bend by about 10 cm
//! float flutter 0.3 0..2 small fast movement
//! float roots 0.5 0..1 darker near the ground, for grass
//! float up 0.5 0..1 normals point to the sky, hides the single leaves
void vertex(inout Vertex v, Params p) {
    const float2 w = v.worldPosition.xz; const float gust = 0.55 + 0.9 * noise(w * 0.05 + v.time * float2(0.35, 0.2)), b = v.position.y / p.stiffness, sway = sin(v.time * 1.7 + dot(w, float2(0.6, 0.4))) * 0.4 + 0.6; const float2 d = float2(0.8, 0.6) * (0.1 * p.wind * gust * sway * b * min(b, 3) * 0.5);
    v.position.xz += d; v.position.y -= dot(d, d) / max(v.position.y * 2, 0.1); v.position += v.normal * sin(v.time * 6 + dot(v.position, float3(17, 23, 19))) * 0.012 * p.flutter * p.wind * gust * min(b, 1);
}
void surface(inout Surface s, Params p, SurfaceInput i) {
    const float k = noise(i.position.xz * 0.7) * 0.5 + noise(i.position.xz * 0.06) * 0.5; s.baseColor *= p.tint * lerp(1, p.dry, saturate((k - 0.35) * 2) * p.dryness) * lerp(1, 0.35 + 0.95 * (1 - i.uv.y), p.roots); s.normal = normalize(lerp(s.normal, float3(0, 1, 0), p.up)); s.roughness = 0.65;
}
