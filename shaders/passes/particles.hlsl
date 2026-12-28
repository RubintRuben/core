// GPU particles. Every emitter owns a ring of particles: new ones overwrite the oldest. One dispatch simulates all emitters, traces collisions against the
// real scene and lights a quarter of the particles; the visible ones go through a counting sort by distance and are drawn before the upscaler.
#include "include/light.hlsl"
#ifdef FAST
#include "include/fast.hlsl"
#else
#include "include/cache.hlsl"
#endif
struct Push { uint emitters, particles, chunks, list, counters, sorted, depth, alive; };
ConstantBuffer<Push> g : register(b0);
#define SORT_BUCKETS 16384
#define AT_LIST 0       // counters: particles to draw, scatter arguments, mesh arguments, alive, then the histogram
#define AT_SCATTER 16
#define AT_MESH 32
#define AT_ALIVE 48
#define AT_HISTOGRAM 64

float3 turn(float4 q, float3 v) { return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
float3 swirl(float3 p, float t) { // divergence free, so particles neither bunch up nor thin out
    float3 s = 0; float a = 1; for (uint i = 0; i < 3; i++) { s += a * float3(sin(p.y + t) + cos(p.z - t * 0.7), sin(p.z + t * 0.9) + cos(p.x + t * 0.4), sin(p.x - t * 0.6) + cos(p.y + t * 0.8)); p = float3(p.y * 1.7 + p.z * 0.9, p.z * 1.7 - p.x * 0.9, p.x * 1.7 + p.y * 0.6) + 3.1; a *= 0.55; } return s * 0.5;
}
float particleSize(Emitter e, Particle p) { return p.size * lerp(1, e.sizes.z, saturate(p.age / p.life)); }
#ifndef FAST
float3 hitNormal(Hit h, float3 dir, out float3 albedo, out float3 emission) { // flat normal towards the ray, plus the untextured material
    Instance inst = loadInstance(h.instance); Geometry geo = loadGeometry(loadMesh(inst.mesh).rayGeometryOffset + h.geometry); const uint3 i = loadIndices(geo, h.prim); const float3 a = mulPoint(inst.world, loadPosition(geo, i.x));
    const float3 n = safeNormalize(cross(mulPoint(inst.world, loadPosition(geo, i.y)) - a, mulPoint(inst.world, loadPosition(geo, i.z)) - a)); Material m = loadMaterial(materialIndex(inst, geo)); albedo = m.baseColor.rgb * (m.texBase != NO_INDEX ? 0.5 : 1); emission = float3(m.emissiveR, m.emissiveG, m.emissiveB) * (m.texEmissive != NO_INDEX ? 0.2 : 1); return dot(n, dir) > 0 ? -n : n;
}
#endif
[numthreads(64, 1, 1)] void simulate(uint3 gid : SV_GroupID, uint ti : SV_GroupIndex) {
    StructuredBuffer<uint2> chunks = ResourceDescriptorHeap[g.chunks]; StructuredBuffer<Emitter> es = ResourceDescriptorHeap[g.emitters]; RWStructuredBuffer<Particle> ps = ResourceDescriptorHeap[g.particles];
    const uint2 ch = chunks[gid.x]; const Emitter e = es[ch.x]; const uint idx = ch.y + ti, local = idx - e.first, order = (local + e.capacity - e.spawnStart) % e.capacity; Particle p = ps[idx]; const float dt = e.prevPosition.w; const bool born = order < e.spawnCount;
    Rng rng; rng.state = pcg(idx + pcg(g_frame.frameIndex + pcg(e.seed))); rng.dim = 0; rng.frame = 0; float3 from = p.position;
    if (born) {
        const float f = (order + rng.white()) / e.spawnCount; p.seed = rng.state; p.life = max(lerp(e.lifeSpeed.x, e.lifeSpeed.y, rng.white()), 1e-3); p.age = (e.flags & EMIT_PREWARM) ? rng.white() * p.life : (1 - f) * dt; p.size = lerp(e.sizes.x, e.sizes.y, rng.white()) * e.position.w;
        const float c = lerp(1, cos(e.shapeSize.w), rng.white()), s = sqrt(saturate(1 - c * c)), a = rng.white() * 2 * PI; float3 d = float3(s * cos(a), c, s * sin(a)), o = 0; const float3 r = float3(rng.white(), rng.white(), rng.white());
        if (e.shape == 1) { const float z = r.x * 2 - 1, q = sqrt(1 - z * z); const float3 u = float3(q * cos(r.y * 2 * PI), z, q * sin(r.y * 2 * PI)); o = u * pow(r.z, 1.0 / 3) * 0.5 * e.shapeSize.xyz; if (e.shapeSize.w > 3.1) d = u; } else if (e.shape == 2) o = (r - 0.5) * e.shapeSize.xyz; else if (e.shape == 3) { const float2 k = diskSample(r.xy) * 0.5; o = float3(k.x, 0, k.y) * e.shapeSize.xyz; }
        p.velocity = turn(e.rotation, d) * lerp(e.lifeSpeed.z, e.lifeSpeed.w, rng.white()) * e.position.w; from = lerp(e.prevPosition.xyz, e.position.xyz, f) + turn(e.rotation, o * e.position.w); p.position = from + p.velocity * p.age - ((e.flags & EMIT_PREWARM) ? float3(0, 0.5 * e.wind.w * p.age * p.age, 0) : 0);
        p.rotation = lerp(e.spin.x, e.spin.y, rng.white()) + p.age * lerp(e.spin.z, e.spin.w, rng.white()); p.ambient = 0; p.sun = 0; if (e.flags & EMIT_PREWARM) from = p.position;
    } else {
        if (e.flags & EMIT_RESET) p.life = 0; if (p.age >= p.life) { if (e.flags & EMIT_RESET) ps[idx] = p; return; } p.age += dt; if (p.age >= p.life) { ps[idx] = p; return; }
        if (e.flags & EMIT_FOLLOW) p.position += e.position.xyz - e.prevPosition.xyz; from = p.position; p.velocity += (e.wind.xyz - p.velocity) * (1 - exp(-e.forces.x * dt)); p.velocity.y -= e.wind.w * dt;
        if (e.forces.y > 0) p.velocity += swirl(p.position / max(e.forces.z, 1e-3) * 2, g_frame.prevCameraPos.w * 0.7) * e.forces.y * dt; p.position += p.velocity * dt; Rng own; own.state = p.seed; own.dim = 0; own.frame = 0; p.rotation += lerp(e.spin.z, e.spin.w, own.white()) * dt;
    }
#ifdef FAST
    if (dt > 0) { // no rays: the maps from above tell where the ground is, the shadow maps what the sun reaches
        if (e.flags & EMIT_COLLIDE) { const float h = topHeight(SHADOW_TOP, p.position.xz); if (h > -1e5 && p.position.y < h && from.y > h - 0.3) { const float3 n = normalize(float3(topHeight(SHADOW_TOP, p.position.xz - float2(0.1, 0)) - topHeight(SHADOW_TOP, p.position.xz + float2(0.1, 0)), 0.2, topHeight(SHADOW_TOP, p.position.xz - float2(0, 0.1)) - topHeight(SHADOW_TOP, p.position.xz + float2(0, 0.1)))), vn = n * min(dot(p.velocity, n), 0); p.velocity = (p.velocity - vn) * (1 - e.surface.y) - vn * e.surface.x; p.position.y = h + 0.008; if (e.flags & EMIT_DIE_ON_HIT) { p.life = 0; ps[idx] = p; return; } } }
        if ((e.flags & EMIT_LIT) && (born || ((idx + g_frame.frameIndex) & 3) == 0)) {
            const float w = max(0.25, 1 / (1 + p.age / (4 * dt))); p.sun = lerp(p.sun, sunVisible(p.position), w); float3 L = ambientLight(float3(0, 1, 0), topHeight(SHADOW_TOP, p.position.xz) > p.position.y + 0.3 ? 0.35 : 1) * 0.7 * INV_PI;
            for (uint i = 0; i < min(g_frame.lightCount, 8u); i++) { LightPick q; if (g_frame.lightCount <= 8) { q.light = i; q.prim = 0; q.invPdf = 1; q.L = loadLight(i); } else { q = pickLight(rng); q.invPdf /= 8; } pickTriangle(q, rng); const LightSample s = sampleLight(q.L, q.prim, p.position, 0.5); L += s.irradiance * q.invPdf * lampShadow(q.light, p.position, 0, 0.5) * 0.1; } p.ambient = lerp(p.ambient, min(L, 100), w);
        }
    }
#else
    if (dt > 0) { // k = 0: did it hit something on its way; k = 1: the light that comes from a random direction, a quarter of the particles per frame
        const bool look = (e.flags & EMIT_LIT) && (born || ((idx + g_frame.frameIndex) & 3) == 0); const float w = max(0.12, 1 / (1 + p.age / (4 * dt)));
        for (uint k = 0; k < 2; k++) {
            float3 o = from, d = p.position - from; float reach = length(d); if (k == 0) { if (!(e.flags & EMIT_COLLIDE) || reach < 1e-5) continue; d /= reach; reach += 0.01; }
            else { if (!look) break; const float z = rng.white() * 2 - 1, a = rng.white() * 2 * PI; d = float3(sqrt(1 - z * z) * float2(cos(a), sin(a)), z); o = p.position; reach = FLT_BIG; }
            const Hit h = traceClosest(o, d, reach, rng.white()); float3 albedo = 0, glow = 0, n = d; if (h.valid) n = hitNormal(h, d, albedo, glow); const float3 at = o + d * h.t;
            if (k == 0) { if (!h.valid) continue; const float3 vn = n * dot(p.velocity, n); p.velocity = (p.velocity - vn) * (1 - e.surface.y) - vn * e.surface.x; p.position = at + n * 0.008; if (e.flags & EMIT_DIE_ON_HIT) { p.life = 0; ps[idx] = p; return; } }
            else { float3 L; if (h.valid) { float3 k, a, g2, through; uint flags, cell; hitPlace(h.instance, h.geometry, h.prim, d, k, flags, through); const float4 c = cacheLookup(at, k, rng, cell); L = c.w > 0 && cacheColor(cell, a, g2) ? g2 + a * c.rgb : glow + albedo * c.rgb; } else L = skyRadiance(d, 3); p.ambient = lerp(p.ambient, min(L, 100), w); }
        }
        if (look) for (uint j = 0; j < 2; j++) { // sun and one of four local lights
            float3 l = 0, add = 0; float dist = FLT_BIG; if (j == 0) { if (!sunEnabled()) continue; l = sunDirectionSample(float2(rng.white(), rng.white())); }
            else { if (g_frame.lightCount == 0) break; float sum = 0, sel = 0; for (uint i = 0; i < 4; i++) { LightPick q = pickLight(rng); pickTriangle(q, rng); const LightSample s = sampleLight(q.L, q.prim, p.position, float2(rng.white(), rng.white())); const float t = luminance(s.irradiance), v = t * q.invPdf / 4; sum += v; if (rng.white() * sum < v) { l = s.dir; dist = s.dist * 0.98; add = s.irradiance; sel = t; } } if (sel <= 0) break; add *= sum / sel * 0.1; } // 0.1 = 1/pi averaged over a ball
            const bool dark = traceShadow(p.position, l, dist, rng.white()); if (j == 0) p.sun = lerp(p.sun, dark ? 0 : 1, w); else if (!dark) p.ambient += min(add, 100) * w; else p.ambient += 0;
        }
    }
#endif
    ps[idx] = p; RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; cn.InterlockedAdd(AT_ALIVE, 1);
    const float radius = particleSize(e, p) * 0.75 + length(p.velocity) * e.sizes.w, z = -mul(g_frame.view, float4(p.position, 1)).z, near = g_frame.cameraPos.w; if (z + radius < near) return; for (uint q = 0; q < 4; q++) if (dot(g_frame.frustum[q], float4(p.position, 1)) < -radius) return;
    const uint bucket = SORT_BUCKETS - 1 - uint(saturate(log2(max(z, near) / near) / log2(5000 / near)) * (SORT_BUCKETS - 1)); uint at; cn.InterlockedAdd(AT_LIST, 1, at); cn.InterlockedAdd(AT_HISTOGRAM + bucket * 4, 1); RWStructuredBuffer<uint2> list = ResourceDescriptorHeap[g.list]; list[at] = uint2(idx | 0, bucket | ch.x << 16);
}
groupshared uint s_sum[256];
[numthreads(256, 1, 1)] void prefix(uint i : SV_GroupIndex) { // histogram to first positions, and the arguments of what follows
    RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; const uint n = SORT_BUCKETS / 256; uint s = 0, k; for (k = 0; k < n; k++) s += cn.Load(AT_HISTOGRAM + (i * n + k) * 4); s_sum[i] = s; GroupMemoryBarrierWithGroupSync();
    uint at = 0; for (k = 0; k < i; k++) at += s_sum[k]; for (k = 0; k < n; k++) { const uint a = AT_HISTOGRAM + (i * n + k) * 4, v = cn.Load(a); cn.Store(a, at); at += v; }
    if (i == 0) { const uint c = cn.Load(AT_LIST); cn.Store3(AT_SCATTER, uint3((c + 63) / 64, 1, 1)); cn.Store3(AT_MESH, uint3((c + 31) / 32, 1, 1)); }
}
[numthreads(64, 1, 1)] void scatter(uint i : SV_DispatchThreadID) {
    RWByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; if (i >= cn.Load(AT_LIST)) return; RWStructuredBuffer<uint2> list = ResourceDescriptorHeap[g.list], o = ResourceDescriptorHeap[g.sorted]; const uint2 v = list[i]; uint at; cn.InterlockedAdd(AT_HISTOGRAM + (v.y & 0xFFFF) * 4, 1, at); o[at] = uint2(v.x, v.y >> 16);
}

struct VOut { float4 pos : SV_Position; float2 uv : UV; };
struct POut { nointerpolation float4 color : COLOR; nointerpolation float3 ambient : AMBIENT; nointerpolation float sun : SUN; nointerpolation float4 fog : FOG; nointerpolation float2 axis : AXIS; nointerpolation float frame : FRAME; nointerpolation uint emitter : EMITTER; };
[outputtopology("triangle")] [numthreads(32, 1, 1)] void msMain(uint3 gid : SV_GroupID, uint ti : SV_GroupIndex, out vertices VOut v[128], out indices uint3 tri[64], out primitives POut pr[64]) {
    ByteAddressBuffer cn = ResourceDescriptorHeap[g.counters]; const uint total = cn.Load(AT_LIST), at = gid.x * 32, n = min(total - min(at, total), 32); SetMeshOutputCounts(n * 4, n * 2); if (ti >= n) return;
    StructuredBuffer<uint2> sorted = ResourceDescriptorHeap[g.sorted]; StructuredBuffer<Particle> ps = ResourceDescriptorHeap[g.particles]; StructuredBuffer<Emitter> es = ResourceDescriptorHeap[g.emitters]; const uint2 s = sorted[at + ti]; const Particle p = ps[s.x]; const Emitter e = es[s.y];
    const float t = saturate(p.age / p.life), size = particleSize(e, p) * 0.5; const float3 look = p.position - g_frame.cameraPos.xyz, dir = safeNormalize(look); float3 right = g_frame.view[0].xyz, up = g_frame.view[1].xyz; float2 ext = size; float c = cos(p.rotation), sn = sin(p.rotation);
    if (e.sizes.w > 0) { const float3 q = p.velocity - dir * dot(p.velocity, dir); const float l = length(q); if (l > 1e-3) { up = q / l; right = normalize(cross(up, dir)); c = 1; sn = 0; ext.y += l * e.sizes.w * 0.5; } }
    const float3 x = right * c + up * sn, y = up * c - right * sn; for (uint k = 0; k < 4; k++) { const float2 q = float2(k & 1 ? 1 : -1, k & 2 ? 1 : -1); v[ti * 4 + k].pos = mul(g_frame.worldToClip, float4(p.position + x * q.x * ext.x + y * q.y * ext.y, 1)); v[ti * 4 + k].uv = q; } tri[ti * 2] = uint3(0, 1, 2) + ti * 4; tri[ti * 2 + 1] = uint3(2, 1, 3) + ti * 4;
    float4 col = e.midpoint > 0 ? (t < e.midpoint ? lerp(e.color0, e.color1, t / e.midpoint) : lerp(e.color1, e.color2, (t - e.midpoint) / max(1 - e.midpoint, 1e-3))) : lerp(e.color0, e.color2, t); col.a *= saturate(t / max(e.fade.x, 1e-4)) * saturate((1 - t) / max(e.fade.y, 1e-4)) * smoothstep(0.10, 0.45, length(look)); // right in front of the lens a speck of dust would be a big star
    POut o; o.color = col; o.ambient = p.ambient; o.sun = p.sun; const float3 f0 = applyFog(0, dir, length(look)); o.fog = float4(f0, saturate(applyFog(1, dir, length(look)).x - f0.x)); o.axis = float2(sn, c); const uint frames = max(e.columns * e.rows, 1); o.frame = frames < 2 ? 0 : e.fade.z > 0 ? fmod(p.age * e.fade.z + (p.seed & 255), frames) : min(t * frames, frames - 1.001); o.emitter = s.y; pr[ti * 2] = o; pr[ti * 2 + 1] = o;
}
struct Out { float4 color : SV_Target0; float4 mask : SV_Target1; };
Out psMain(VOut i, POut p) {
    StructuredBuffer<Emitter> es = ResourceDescriptorHeap[g.emitters]; const Emitter e = es[p.emitter]; Texture2D<float> dT = ResourceDescriptorHeap[g.depth]; const float z = i.pos.w, scene = dT[uint2(i.pos.xy)]; float a = p.color.a; float3 tint = p.color.rgb; const float r2 = dot(i.uv, i.uv);
    if (e.texture != NO_INDEX) {
        Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex(e.texture)]; const float2 grid = float2(max(e.columns, 1), max(e.rows, 1)), uv = float2(i.uv.x, -i.uv.y) * 0.499 + 0.5, dx = ddx(uv) / grid, dy = ddy(uv) / grid; const uint n = uint(grid.x * grid.y), f = uint(p.frame), f1 = e.fade.z > 0 ? (f + 1) % n : min(f + 1, n - 1);
        float4 c = t.SampleGrad(s_clamp, (uv + float2(f % uint(grid.x), f / uint(grid.x))) / grid, dx, dy); if (n > 1) c = lerp(c, t.SampleGrad(s_clamp, (uv + float2(f1 % uint(grid.x), f1 / uint(grid.x))) / grid, dx, dy), frac(p.frame)); tint *= c.rgb; a *= c.a;
    } else a *= sq(saturate(1 - r2));
    if (scene > 0 && e.forces.w > 0) a *= saturate((scene - z) / e.forces.w); a *= saturate((z - g_frame.cameraPos.w) * 4); if (a < 0.002) discard;
    float3 c = tint * e.surface.z; if (e.flags & EMIT_LIT) { // a soft ball: light wraps around it, and the sun shines through its thin parts
        const float2 q = float2(i.uv.x * p.axis.y - i.uv.y * p.axis.x, i.uv.x * p.axis.x + i.uv.y * p.axis.y); const float3 dir = normalize(worldFromDepth(uint2(i.pos.xy), 1) - g_frame.cameraPos.xyz), n = normalize(g_frame.view[0].xyz * q.x + g_frame.view[1].xyz * q.y - dir * sqrt(max(1 - r2, 0.05)));
        c += tint * (p.ambient * (0.85 + 0.3 * n.y) + g_frame.sunColor.rgb * p.sun * (INV_PI * (0.22 + 0.78 * sq(0.5 + 0.5 * dot(n, g_frame.sunDirection.xyz))) + phaseMie(dot(dir, g_frame.sunDirection.xyz)) * 0.25 * (1 - a)));
    }
    const float solid = a * (1 - e.surface.w); Out o; o.color = float4(min(finite3(c * p.fog.w * a + p.fog.rgb * solid) * g_frame.exposure, 60000), solid); const float m = saturate(max(solid, luminance(o.color.rgb))); o.mask = float4(m, 0, 0, m); return o;
}
