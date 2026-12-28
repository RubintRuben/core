// Flickering projection with scan lines and a bright rim.
//! color tint 0.1,0.7,1
//! float brightness 3 0..100 kilo-nits
//! float lines 90 1..1000 scan lines per metre
//! float speed 0.6 0..10
//! float opacity 0.35 0..1
float alpha(float a, Params p, SurfaceInput i) { float l = 0.5 + 0.5 * sin((i.position.y - i.time * p.speed * 0.1) * p.lines * 6.283); return p.opacity * (0.35 + 0.65 * l) * (noise(float2(i.time * 18, floor(i.position.y * 12))) > 0.06 ? 1 : 0.3); }
void surface(inout Surface s, Params p, SurfaceInput i) { float rim = pow(1 - saturate(abs(dot(i.normal, i.viewDir))), 2.5); s.baseColor = 0; s.metallic = 0; s.emissive = p.tint * p.brightness * (0.25 + rim * 2); }
