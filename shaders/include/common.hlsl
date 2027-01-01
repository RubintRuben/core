#ifndef CORE_COMMON_HLSL
#define CORE_COMMON_HLSL
#include "shared.h"

ConstantBuffer<FrameConstants> g_frame : register(b1);
SamplerState s_wrap : register(s0);
SamplerState s_clamp : register(s1);
SamplerState s_point : register(s2);
SamplerState s_aniso : register(s3);

static const float PI = 3.14159265359;
static const float INV_PI = 0.31830988618;
static const float FLT_BIG = 1e30;

float luminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float sq(float x) { return x * x; }
float max3(float3 v) { return max(v.x, max(v.y, v.z)); }
float3 safeNormalize(float3 v) { float l = dot(v, v); return l > 1e-20 ? v * rsqrt(l) : float3(0, 1, 0); }
bool isFinite3(float3 v) { return all((asuint(v) & 0x7F800000) != 0x7F800000); } // on the bits: compilers may drop isnan and isfinite as fast math
float3 finite3(float3 v) { return isFinite3(v) ? v : 0; }
float3 toHalf(float3 v) { return clamp(finite3(v), 0, 60000); } // light for 16 bit float targets: anything above 65504 becomes infinite there, and then NaN in the filters that follow

// ---- packing -------------------------------------------------------------------------------------------------------
float2 octWrap(float2 v) { return (1 - abs(v.yx)) * select(v.xy >= 0, 1.0, -1.0); }
float2 octEncode(float3 n) { n /= abs(n.x) + abs(n.y) + abs(n.z); return n.z >= 0 ? n.xy : octWrap(n.xy); }
float3 octDecode(float2 e) { float3 n = float3(e, 1 - abs(e.x) - abs(e.y)); float t = saturate(-n.z); n.xy += select(n.xy >= 0, -t, t); return normalize(n); }
float2 unpackSnorm16x2(uint v) { return max(float2(int2(v << 16, v) >> 16) / 32767.0, -1); }
uint packSnorm16x2(float2 v) { int2 i = int2(round(clamp(v, -1, 1) * 32767)); return (uint(i.x) & 0xFFFF) | (uint(i.y) << 16); }
uint packHalf2(float2 v) { return f32tof16(v.x) | (f32tof16(v.y) << 16); }
float2 unpackHalf2(uint v) { return f16tof32(uint2(v & 0xFFFF, v >> 16)); }

// ---- transforms ----------------------------------------------------------------------------------------------------
float3 mulPoint(float4 m[3], float3 p) { float4 v = float4(p, 1); return float3(dot(m[0], v), dot(m[1], v), dot(m[2], v)); }
float3 mulVector(float4 m[3], float3 p) { return float3(dot(m[0].xyz, p), dot(m[1].xyz, p), dot(m[2].xyz, p)); }
// inverse transpose times normal, up to scale: cofactor matrix handles non uniform and negative scale
float3 mulNormal(float4 m[3], float3 n) {
    float3 a = float3(m[0].x, m[1].x, m[2].x), b = float3(m[0].y, m[1].y, m[2].y), c = float3(m[0].z, m[1].z, m[2].z);
    float3 r = cross(b, c) * n.x + cross(c, a) * n.y + cross(a, b) * n.z;
    return normalize(dot(cross(a, b), c) < 0 ? -r : r);
}
void basis(float3 n, out float3 t, out float3 b) { // Duff et al. 2017
    float s = n.z >= 0 ? 1.0 : -1.0, a = -1.0 / (s + n.z), c = n.x * n.y * a;
    t = float3(1 + s * n.x * n.x * a, s * c, -s * n.x); b = float3(c, s + n.y * n.y * a, -n.y);
}
float3 toWorld(float3 v, float3 n) { float3 t, b; basis(n, t, b); return t * v.x + b * v.y + n * v.z; }

// ---- camera --------------------------------------------------------------------------------------------------------
float2 pixelUv(uint2 px) { return (float2(px) + 0.5 - float2(g_frame.jitterX, g_frame.jitterY)) * float2(g_frame.invRenderW, g_frame.invRenderH); }
float3 primaryRay(float2 uv) { return g_frame.rayCorner.xyz + uv.x * g_frame.rayDx.xyz + uv.y * g_frame.rayDy.xyz; } // length = 1 / cos, i.e. view depth 1
float3 worldFromDepth(uint2 px, float viewDepth) { return g_frame.cameraPos.xyz + primaryRay(pixelUv(px)) * viewDepth; }
// Where the surface in this pixel, now at p, was in the world one picture ago. Everything that looks for the memory of a surface has to ask this: a weapon in the hand, a door or a ball take their light with them
float3 lastPlace(uint2 px, float3 p) { Texture2D<float4> t = ResourceDescriptorHeap[g_frame.shifted]; return p + t[px].xyz; }
bool isLive(uint2 px) { Texture2D<float4> t = ResourceDescriptorHeap[g_frame.shifted]; return t[px].w > 0.1; }
bool isHeld(uint2 px) { Texture2D<float4> t = ResourceDescriptorHeap[g_frame.shifted]; return t[px].w > 0.5; }
// How much of its reflection a pixel follows itself, the rest is what the probes saw. One ray per pixel is grain where nothing stands still long enough to be averaged: a weapon in the hand gives up earlier
#define OWN_MIRROR 0.45
float ownMirror(uint2 px, float roughness) { const float from = isHeld(px) ? 0.15 : OWN_MIRROR - 0.1; return 1 - smoothstep(from, from + 0.1, roughness); }
float lastDepth(uint2 px, float3 p) { return -mul(g_frame.prevView, float4(lastPlace(px, p), 1)).z; }

// ---- random numbers: per pixel hash + golden ratio progression over frames (white in space, low discrepancy in time) ------------
uint pcg(uint v) { uint s = v * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u; return (w >> 22u) ^ w; }
struct Rng {
    uint state, dim, frame;
    float next() { // additive recurrence in time, randomised per pixel and dimension
        state = pcg(state + dim * 0x9E3779B9u); dim++;
        return frac(float(state >> 8) * (1.0 / 16777216.0) + float(frame & 1023u) * 0.61803398875);
    }
    float white() { state = pcg(state); return float(pcg(state ^ frame * 0x9E3779B9u) >> 8) * (1.0 / 16777216.0); } // another number in every frame, and the sequences of next() stay as they are
    float2 next2() { // R2 sequence
        state = pcg(state + dim * 0x9E3779B9u); uint s2 = pcg(state); dim++;
        return frac(float2(state >> 8, s2 >> 8) * (1.0 / 16777216.0) + float(frame & 1023u) * float2(0.75487766625, 0.56984029100));
    }
};
Rng makeRng(uint2 px, uint frame, uint salt) { Rng r; if (g_frame.flags & FRAME_FLAG_WHITE_NOISE) { r.state = pcg(px.x + pcg(px.y + pcg(frame + pcg(salt)))); r.dim = 0; r.frame = 0; return r; } r.state = pcg(px.x + pcg(px.y + pcg(salt))); r.dim = 0; r.frame = frame; return r; }
Rng makeRngWhite(uint2 px, uint frame, uint salt) { Rng r; r.state = pcg(px.x + pcg(px.y + pcg(frame + pcg(salt)))); r.dim = 0; r.frame = 0; return r; }

float2 diskSample(float2 u) { float r = sqrt(u.x), a = 2 * PI * u.y; return r * float2(cos(a), sin(a)); }
float3 cosineSample(float2 u) { float2 d = diskSample(u); return float3(d, sqrt(max(0, 1 - u.x))); }

// ---- global scene buffers ------------------------------------------------------------------------------------------
Instance loadInstance(uint i) { StructuredBuffer<Instance> b = ResourceDescriptorHeap[g_frame.instances]; return b[i]; }
Mesh loadMesh(uint i) { StructuredBuffer<Mesh> b = ResourceDescriptorHeap[g_frame.meshes]; return b[i]; }
Geometry loadGeometry(uint i) { StructuredBuffer<Geometry> b = ResourceDescriptorHeap[g_frame.geometries]; return b[i]; }
uint materialIndex(Instance inst, Geometry g) {
    if (inst.materialTable == NO_INDEX) return g.material;
    StructuredBuffer<uint> t = ResourceDescriptorHeap[g_frame.materialTable]; uint m = t[inst.materialTable + g.submesh]; return m == NO_INDEX ? g.material : m;
}
Material loadMaterial(uint i) { StructuredBuffer<Material> b = ResourceDescriptorHeap[g_frame.materials]; return b[i]; }

// Self intersection free ray origins (Waechter & Binder, Ray Tracing Gems)
// Start of a ray at a surface. The place is known the less exactly the further it is from the middle of the world and from the eye (it is computed from the depth of the picture): the distance grows with both.
// Steps of the last digits of each coordinate alone are not enough: a door that stands almost on a plane through the middle of the world threw its shadow on itself, in stripes
float3 offsetRay(float3 p, float3 n) { return p + n * (2e-5 + 4e-6 * (max3(abs(p)) + max3(abs(p - g_frame.cameraPos.xyz)))); }
// Sharp history lookup in 5 taps: repeated bilinear filtering would blur whatever is accumulated
float3 catmullRom(Texture2D<float4> t, float2 uv, float2 size) {
    float2 p = uv * size, c = floor(p - 0.5) + 0.5, f = p - c, w0 = f * (-0.5 + f * (1 - 0.5 * f)), w1 = 1 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2, o = w2 / w12, u0 = (c - 1) / size, u3 = (c + 2) / size, u12 = (c + o) / size;
    float4 r = float4(t.SampleLevel(s_clamp, float2(u12.x, u0.y), 0).rgb, 1) * w12.x * w0.y + float4(t.SampleLevel(s_clamp, float2(u0.x, u12.y), 0).rgb, 1) * w0.x * w12.y + float4(t.SampleLevel(s_clamp, u12, 0).rgb, 1) * w12.x * w12.y + float4(t.SampleLevel(s_clamp, float2(u3.x, u12.y), 0).rgb, 1) * w3.x * w12.y + float4(t.SampleLevel(s_clamp, float2(u12.x, u3.y), 0).rgb, 1) * w12.x * w3.y; return max(r.rgb / r.a, 0);
}
#endif
