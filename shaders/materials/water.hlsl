// Water surface with moving waves, foam on the crests and depth tinted light. Use on core:grid<N> (big waves need a cell every ~0.3 wavelengths) with transmission 1, ior 1.33, attenuation e.g. 0.35,0.07,0.05.
//! float height 0.25 0..10 of the biggest waves, in metres
//! float wavelength 9 0.2..200 of the biggest waves, in metres
//! float direction 30 degrees
//! float speed 1 0..5
//! float ripples 0.35 0..2 strength of the small ripples that only bend the light
//! float choppiness 0.8 0..1 sharp crests
//! float foam 0.5 0..1
//! color foamColor 0.9,0.95,1
float3 wave(float2 p, float2 d, float len, float amp, float t, float chop) { float k = 6.2831853 / len, w = sqrt(9.81 * k), a = dot(d, p) * k - w * t; return float3(d.x * -sin(a) * amp * chop, cos(a) * amp, d.y * -sin(a) * amp * chop); }
float2 turn(float degrees) { float a = degrees * 0.01745329; return float2(cos(a), sin(a)); }
float3 waves(float2 w, Params p, float t) { float3 o = 0; float len = p.wavelength, amp = p.height * 0.5; t *= p.speed; for (uint i = 0; i < 6; i++) { o += wave(w, turn(p.direction + (i * 137.5 % 100) - 45 * (i > 0)), len, amp, t, p.choppiness); len *= 0.62; amp *= 0.6; } return o; }
void vertex(inout Vertex v, Params p) { v.position += waves(v.worldPosition.xz, p, v.time); }
float ripple(float2 q, float t) { return fbm(q * 1.3 + float2(t * 0.35, t * 0.2), 3) + fbm(q * 2.1 - float2(t * 0.28, -t * 0.31), 3); }
void surface(inout Surface s, Params p, SurfaceInput i) {
    float2 w = i.position.xz; float t = i.time * p.speed, fade = saturate(1 - i.pixelSize * 3), e = 0.04; // ripples smaller than a pixel would only sparkle
    if (p.ripples > 0 && fade > 0) { float h = ripple(w, t); s.normal = normalize(s.normal + float3(h - ripple(w + float2(e, 0), t), 0, h - ripple(w + float2(0, e), t)) / e * 0.12 * p.ripples * fade); }
    s.roughness = lerp(0.02, 0.12, saturate(i.pixelSize * 2)); float crest = saturate((waves(w, p, i.time).y / max(p.height, 1e-3) - 0.35) * 2.5), f = saturate(crest * p.foam * 2 * smoothstep(0.35, 0.75, fbm(w * 1.7 + t * 0.15, 4)));
    s.baseColor = lerp(s.baseColor, p.foamColor, f); s.transmission *= 1 - f; s.roughness = lerp(s.roughness, 0.7, f);
}
