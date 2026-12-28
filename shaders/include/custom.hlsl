// What project shaders (.mat "shader") can use. A shader file defines any of
//   void surface(inout Surface s, Params p, SurfaceInput i)      changes baseColor, roughness, metallic, emissive (kilo-nits), normal, transmission ... after the standard material
//   float alpha(float a, Params p, SurfaceInput i)               opacity; a = the standard one. The material becomes a cut-out unless its alphaMode is Blend
//   void vertex(inout Vertex v, Params p)                        moves v.position (object space) every frame; normals follow. Seen by rasteriser and rays alike
// and lists its parameters in lines like   //! float speed 1 0..5 how fast it runs     types: float float2 float3 float4 color int texture normalmap datamap
#ifndef CORE_CUSTOM_HLSL
#define CORE_CUSTOM_HLSL
struct SurfaceInput {
    float2 uv; float3 position, objectPosition; float3 normal, geoNormal; float4 tangent; float3 viewDir; // position and vectors in world space; viewDir points to the viewer
    float pixelSize; float uvSize;          // what one pixel covers, in metres and in uv units
    float2 uvDx, uvDy; float3 posDx, posDy; bool primary; // exact gradients, for directly visible pixels only
    float time; uint material, entity;
};
struct Vertex { float3 position, normal, worldPosition; float2 uv; float time; uint index; };
struct ParamBlock { uint v[32]; };

// ---- textures: handles are 0xFFFFFFFF when nothing is assigned ----
bool hasTex(uint t) { return t != NO_INDEX; }
float texLod(uint t, float size) { Texture2D<float4> x = ResourceDescriptorHeap[NonUniformResourceIndex(t)]; float w, h; x.GetDimensions(w, h); return log2(max(size, 1e-9) * sqrt(w * h)); }
float4 tex(uint t, float2 uv, SurfaceInput i, float scale = 1) { // scale: how much faster than i.uv the given uv runs
    if (t == NO_INDEX) return 1; Texture2D<float4> x = ResourceDescriptorHeap[NonUniformResourceIndex(t)];
    return i.primary ? x.SampleGrad(s_aniso, uv, i.uvDx * scale, i.uvDy * scale) : x.SampleLevel(s_wrap, uv, texLod(t, i.uvSize * scale));
}
float4 texPlane(uint t, float2 metres, float2 dx, float2 dy, float repeat, SurfaceInput i) { if (t == NO_INDEX) return 1; Texture2D<float4> x = ResourceDescriptorHeap[NonUniformResourceIndex(t)]; return i.primary ? x.SampleGrad(s_aniso, metres / repeat, dx / repeat, dy / repeat) : x.SampleLevel(s_wrap, metres / repeat, texLod(t, i.pixelSize / repeat)); }
float4 texTop(uint t, float repeat, SurfaceInput i) { return texPlane(t, i.position.xz, i.posDx.xz, i.posDy.xz, repeat, i); } // projected from above, one repeat per that many metres
float4 texTriplanar(uint t, float repeat, SurfaceInput i, float sharp = 6) {
    float3 w = pow(abs(i.normal), sharp); if (!i.primary) w = w.y >= max(w.x, w.z) ? float3(0, 1, 0) : w.x > w.z ? float3(1, 0, 0) : float3(0, 0, 1); /* one projection is enough for rays */ w /= w.x + w.y + w.z; float4 c = 0;
    if (w.y > 0.02) c += texTop(t, repeat, i) * w.y; if (w.x > 0.02) c += texPlane(t, float2(i.position.z, -i.position.y), float2(i.posDx.z, -i.posDx.y), float2(i.posDy.z, -i.posDy.y), repeat, i) * w.x; if (w.z > 0.02) c += texPlane(t, float2(i.position.x, -i.position.y), float2(i.posDx.x, -i.posDx.y), float2(i.posDy.x, -i.posDy.y), repeat, i) * w.z; return c;
}
float3 unpackNormal(float4 t, float strength = 1) { float2 xy = (t.xy * 2 - 1) * strength; return float3(xy, sqrt(saturate(1 - dot(xy, xy)))); }
float3 tangentToWorld(float3 n, SurfaceInput i) { float3 t = safeNormalize(i.tangent.xyz - i.normal * dot(i.normal, i.tangent.xyz)), b = cross(i.normal, t) * i.tangent.w; return normalize(t * n.x + b * n.y + i.normal * n.z); }
float3 topToWorld(float3 n, float3 surfaceNormal) { return normalize(float3(surfaceNormal.x + n.x, surfaceNormal.y * n.z, surfaceNormal.z + n.y)); } // normal map projected from above (whiteout blending)

// ---- wind: set in the Environment, the same for all plants ----
float2 windDirection() { return g_frame.wind.xy; } float windStrength() { return g_frame.wind.z; } // 1 = a breeze
float windTime() { return g_frame.wind.w; } // seconds of a breeze: runs faster in a storm, without jumps when the wind changes

// ---- noise, all roughly in 0..1 ----
float hash1(float2 p) { uint2 q = uint2(int2(floor(p))); return float(pcg(q.x + pcg(q.y)) >> 8) / 16777216.0; }
float hash1(float3 p) { uint3 q = uint3(int3(floor(p))); return float(pcg(q.x + pcg(q.y + pcg(q.z))) >> 8) / 16777216.0; }
float2 hash2(float2 p) { return float2(hash1(p), hash1(p + 71.0)); }
float noise(float2 p) { float2 i = floor(p), f = p - i; f = f * f * f * (f * (f * 6 - 15) + 10); const uint2 q = uint2(int2(i)); const uint a = pcg(q.y), b = pcg(q.y + 1); const float4 h = float4(uint4(pcg(q.x + a), pcg(q.x + 1 + a), pcg(q.x + b), pcg(q.x + 1 + b)) >> 8) / 16777216.0; return lerp(lerp(h.x, h.y, f.x), lerp(h.z, h.w, f.x), f.y); } // hash1 of the corners
float noise(float3 p) { float3 i = floor(p), f = p - i; f = f * f * (3 - 2 * f); const uint3 q = uint3(int3(i)); const uint z0 = pcg(q.z), z1 = pcg(q.z + 1); const uint4 y = uint4(pcg(q.y + z0), pcg(q.y + 1 + z0), pcg(q.y + z1), pcg(q.y + 1 + z1)); const float4 a = float4(uint4(pcg(q.x + y.x), pcg(q.x + y.y), pcg(q.x + y.z), pcg(q.x + y.w)) >> 8) / 16777216.0, b = float4(uint4(pcg(q.x + 1 + y.x), pcg(q.x + 1 + y.y), pcg(q.x + 1 + y.z), pcg(q.x + 1 + y.w)) >> 8) / 16777216.0, c = lerp(a, b, f.x); return lerp(lerp(c.x, c.y, f.y), lerp(c.z, c.w, f.y), f.z); }
float fbm(float2 p, uint octaves = 5) { float s = 0, a = 0.5, n = 0; for (uint i = 0; i < octaves; i++) { s += noise(p) * a; n += a; a *= 0.5; p = float2(p.x * 1.6 - p.y * 1.2, p.x * 1.2 + p.y * 1.6) + 17.3; } return s / n; }
float fbm(float3 p, uint octaves = 5) { float s = 0, a = 0.5, n = 0; for (uint i = 0; i < octaves; i++) { s += noise(p) * a; n += a; a *= 0.5; p = p * 2.03 + 17.3; } return s / n; }
float2 voronoi(float2 p) { float2 c = floor(p), f = p - c; float a = 8, b = 8; for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { float2 o = float2(x, y), r = o + hash2(c + o) - f; float d = dot(r, r); if (d < a) { b = a; a = d; } else b = min(b, d); } return sqrt(float2(a, b)); } // distance to the nearest and second nearest point; y - x is small at the borders

#ifdef CORE_CUSTOM_CHECK
#include "include/custom_none.hlsl"
#else
#include "project/custom.hlsl" // generated from the shaders the project uses
#endif
#endif
