// Burns away with glowing edges while amount goes from 0 to 1.
//! float amount 0.4 0..1
//! float scale 6 0.1..100 noise cells per metre
//! float edge 0.06 0..0.5
//! color glow 1,0.35,0.05
//! float brightness 8 0..1000 kilo-nits
float level(float3 q, Params p) { return fbm(q * p.scale, 4) * 1.15 - 0.075; }
float alpha(float a, Params p, SurfaceInput i) { return level(i.position, p) < p.amount ? 0 : a; }
void surface(inout Surface s, Params p, SurfaceInput i) { s.emissive += p.glow * p.brightness * (1 - smoothstep(0, p.edge, level(i.position, p) - p.amount)) * (p.amount > 0); }
