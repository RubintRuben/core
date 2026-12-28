// Core Engine - math. Right-handed, Y up, -Z forward, metres. Matrices are row-major and multiply column vectors: v' = M * v.
#pragma once
#include "base/base.h"
#include <cmath>
#include <immintrin.h>

namespace core {
inline constexpr f32 kPi = 3.14159265358979f;
inline constexpr f32 kDeg = kPi / 180.f;
inline f32 radians(f32 d) { return d * kDeg; }
inline f32 degrees(f32 r) { return r / kDeg; }
template <class T> constexpr T min(T a, T b) { return a < b ? a : b; }
template <class T> constexpr T max(T a, T b) { return a > b ? a : b; }
template <class T> constexpr T clamp(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline f32 saturate(f32 v) { return clamp(v, 0.f, 1.f); }
inline f32 lerp(f32 a, f32 b, f32 t) { return a + (b - a) * t; }
inline f32 damp(f32 a, f32 b, f32 rate, f32 dt) { return lerp(b, a, std::exp(-rate * dt)); } // frame-rate independent smoothing

struct float2 {
    f32 x = 0, y = 0;
    constexpr float2() = default; constexpr float2(f32 v) : x(v), y(v) {} constexpr float2(f32 a, f32 b) : x(a), y(b) {}
    bool operator==(const float2&) const = default;
};
inline float2 operator+(float2 a, float2 b) { return {a.x + b.x, a.y + b.y}; }
inline float2 operator-(float2 a, float2 b) { return {a.x - b.x, a.y - b.y}; }
inline float2 operator*(float2 a, f32 s) { return {a.x * s, a.y * s}; } inline float2 operator*(f32 s, float2 a) { return a * s; } inline float2 operator*(float2 a, float2 b) { return {a.x * b.x, a.y * b.y}; } inline float2 operator/(float2 a, f32 s) { return {a.x / s, a.y / s}; } inline float2 operator/(float2 a, float2 b) { return {a.x / b.x, a.y / b.y}; } inline float2 operator-(float2 a) { return {-a.x, -a.y}; }
inline float2& operator+=(float2& a, float2 b) { a.x += b.x; a.y += b.y; return a; } inline float2& operator-=(float2& a, float2 b) { a.x -= b.x; a.y -= b.y; return a; } inline float2& operator*=(float2& a, f32 s) { a.x *= s; a.y *= s; return a; }
inline f32 dot(float2 a, float2 b) { return a.x * b.x + a.y * b.y; }
inline f32 length(float2 a) { return std::sqrt(dot(a, a)); } inline float2 normalize(float2 a) { const f32 l = length(a); return l > 1e-12f ? float2(a.x / l, a.y / l) : float2(); } inline float2 lerp(float2 a, float2 b, f32 t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

struct float3 {
    f32 x = 0, y = 0, z = 0;
    constexpr float3() = default; constexpr float3(f32 v) : x(v), y(v), z(v) {} constexpr float3(f32 a, f32 b, f32 c) : x(a), y(b), z(c) {}
    f32& operator[](int i) { return (&x)[i]; } f32 operator[](int i) const { return (&x)[i]; }
    float2 xy() const { return {x, y}; }
    float3& operator+=(float3 b) { x += b.x; y += b.y; z += b.z; return *this; }
    float3& operator-=(float3 b) { x -= b.x; y -= b.y; z -= b.z; return *this; }
    float3& operator*=(f32 s) { x *= s; y *= s; z *= s; return *this; }
    bool operator==(const float3&) const = default;
};
inline float3 operator+(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline float3 operator-(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float3 operator-(float3 a) { return {-a.x, -a.y, -a.z}; }
inline float3 operator*(float3 a, float3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float3 operator*(float3 a, f32 s) { return {a.x * s, a.y * s, a.z * s}; }
inline float3 operator*(f32 s, float3 a) { return a * s; }
inline float3 operator/(float3 a, f32 s) { return a * (1.f / s); }
inline float3 operator/(float3 a, float3 b) { return {a.x / b.x, a.y / b.y, a.z / b.z}; }
inline f32 dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float3 cross(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline f32 lengthSq(float3 a) { return dot(a, a); }
inline f32 lengthSq(float2 a) { return a.x * a.x + a.y * a.y; }
inline f32 length(float3 a) { return std::sqrt(dot(a, a)); }
inline f32 distance(float3 a, float3 b) { return length(a - b); }
inline float3 normalize(float3 a) { f32 l = length(a); return l > 1e-20f ? a / l : float3(0, 0, 0); }
inline float3 min(float3 a, float3 b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
inline float3 max(float3 a, float3 b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline float3 clamp(float3 v, float3 lo, float3 hi) { return min(max(v, lo), hi); }
inline float3 lerp(float3 a, float3 b, f32 t) { return a + (b - a) * t; }
inline float3 damp(float3 a, float3 b, f32 rate, f32 dt) { return lerp(b, a, std::exp(-rate * dt)); }
inline float3 abs(float3 a) { return {std::fabs(a.x), std::fabs(a.y), std::fabs(a.z)}; }
inline f32 maxComponent(float3 a) { return max(a.x, max(a.y, a.z)); }

struct alignas(16) float4 {
    f32 x = 0, y = 0, z = 0, w = 0;
    constexpr float4() = default; constexpr float4(f32 a, f32 b, f32 c, f32 d) : x(a), y(b), z(c), w(d) {} constexpr float4(float3 v, f32 d) : x(v.x), y(v.y), z(v.z), w(d) {}
    f32& operator[](int i) { return (&x)[i]; } f32 operator[](int i) const { return (&x)[i]; }
    float3 xyz() const { return {x, y, z}; }
    bool operator==(const float4&) const = default;
};
inline float4 operator+(float4 a, float4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline float4 operator-(float4 a, float4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline float4 operator*(float4 a, f32 s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline f32 dot(float4 a, float4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

struct quat {
    f32 x = 0, y = 0, z = 0, w = 1;
    constexpr quat() = default; constexpr quat(f32 a, f32 b, f32 c, f32 d) : x(a), y(b), z(c), w(d) {}
    bool operator==(const quat&) const = default;
};
inline quat operator*(quat a, quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline quat conjugate(quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline quat normalize(quat q) { f32 l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); return l > 1e-20f ? quat{q.x / l, q.y / l, q.z / l, q.w / l} : quat{}; }
inline float3 rotate(quat q, float3 v) { float3 u{q.x, q.y, q.z}; float3 t = cross(u, v) * 2.f; return v + t * q.w + cross(u, t); }
inline quat axisAngle(float3 axis, f32 angle) { f32 s = std::sin(angle * .5f); axis = normalize(axis); return {axis.x * s, axis.y * s, axis.z * s, std::cos(angle * .5f)}; }
inline quat slerp(quat a, quat b, f32 t) {
    f32 d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) { b = {-b.x, -b.y, -b.z, -b.w}; d = -d; }
    if (d > .9995f) return normalize(quat{lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t), lerp(a.w, b.w, t)});
    f32 th = std::acos(d), s = 1.f / std::sin(th), wa = std::sin((1 - t) * th) * s, wb = std::sin(t * th) * s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}
// Euler angles in degrees, applied Y (yaw) * X (pitch) * Z (roll)
inline quat fromEuler(float3 deg) { return axisAngle({0, 1, 0}, deg.y * kDeg) * axisAngle({1, 0, 0}, deg.x * kDeg) * axisAngle({0, 0, 1}, deg.z * kDeg); }
CORE_API float3 toEuler(quat q);
CORE_API quat lookRotation(float3 forward, float3 up = {0, 1, 0}); // rotation whose -Z axis points along forward

struct mat4 {
    float4 r[4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    float4& operator[](int i) { return r[i]; } const float4& operator[](int i) const { return r[i]; }
    float3 column(int c) const { return {r[0][c], r[1][c], r[2][c]}; }
    float3 position() const { return column(3); }
};
inline mat4 operator*(const mat4& a, const mat4& b) {
    mat4 o;
    __m128 b0 = _mm_load_ps(&b.r[0].x), b1 = _mm_load_ps(&b.r[1].x), b2 = _mm_load_ps(&b.r[2].x), b3 = _mm_load_ps(&b.r[3].x);
    for (int i = 0; i < 4; i++) {
        __m128 v = _mm_mul_ps(_mm_set1_ps(a.r[i].x), b0);
        v = _mm_fmadd_ps(_mm_set1_ps(a.r[i].y), b1, v); v = _mm_fmadd_ps(_mm_set1_ps(a.r[i].z), b2, v); v = _mm_fmadd_ps(_mm_set1_ps(a.r[i].w), b3, v);
        _mm_store_ps(&o.r[i].x, v);
    }
    return o;
}
inline float4 operator*(const mat4& m, float4 v) { return {dot(m.r[0], v), dot(m.r[1], v), dot(m.r[2], v), dot(m.r[3], v)}; }
inline float3 transformPoint(const mat4& m, float3 p) { float4 v(p, 1); return {dot(m.r[0], v), dot(m.r[1], v), dot(m.r[2], v)}; }
inline float3 transformVector(const mat4& m, float3 p) { float4 v(p, 0); return {dot(m.r[0], v), dot(m.r[1], v), dot(m.r[2], v)}; }
inline mat4 transpose(const mat4& m) { mat4 o; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o.r[i][j] = m.r[j][i]; return o; }
CORE_API mat4 inverse(const mat4& m);
CORE_API mat4 inverseAffine(const mat4& m);
inline mat4 composeTRS(float3 t, quat q, float3 s) {
    f32 xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    mat4 m;
    m.r[0] = {(1 - 2 * (yy + zz)) * s.x, 2 * (xy - wz) * s.y, 2 * (xz + wy) * s.z, t.x};
    m.r[1] = {2 * (xy + wz) * s.x, (1 - 2 * (xx + zz)) * s.y, 2 * (yz - wx) * s.z, t.y};
    m.r[2] = {2 * (xz - wy) * s.x, 2 * (yz + wx) * s.y, (1 - 2 * (xx + yy)) * s.z, t.z};
    m.r[3] = {0, 0, 0, 1};
    return m;
}
CORE_API void decomposeTRS(const mat4& m, float3& t, quat& q, float3& s);
CORE_API quat quatFromMatrix(const mat4& m); // expects an orthonormal upper 3x3
// Reverse-Z infinite projection: depth 1 at the near plane, 0 at infinity
inline mat4 perspectiveInfReverse(f32 fovY, f32 aspect, f32 zNear) {
    f32 f = 1.f / std::tan(fovY * .5f); mat4 m;
    m.r[0] = {f / aspect, 0, 0, 0}; m.r[1] = {0, f, 0, 0}; m.r[2] = {0, 0, 0, zNear}; m.r[3] = {0, 0, -1, 0};
    return m;
}

struct AABB {
    float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void add(float3 p) { lo = core::min(lo, p); hi = core::max(hi, p); }
    void add(const AABB& b) { lo = core::min(lo, b.lo); hi = core::max(hi, b.hi); }
    bool valid() const { return lo.x <= hi.x; }
    float3 center() const { return (lo + hi) * .5f; }
    float3 extent() const { return (hi - lo) * .5f; }
};
inline AABB transformAABB(const mat4& m, const AABB& b) {
    float3 c = transformPoint(m, b.center()), e = b.extent();
    float3 n{std::fabs(m.r[0].x) * e.x + std::fabs(m.r[0].y) * e.y + std::fabs(m.r[0].z) * e.z,
             std::fabs(m.r[1].x) * e.x + std::fabs(m.r[1].y) * e.y + std::fabs(m.r[1].z) * e.z,
             std::fabs(m.r[2].x) * e.x + std::fabs(m.r[2].y) * e.y + std::fabs(m.r[2].z) * e.z};
    AABB o; o.lo = c - n; o.hi = c + n; return o;
}
inline f32 maxScale(const mat4& m) { return std::sqrt(max(lengthSq(m.column(0)), max(lengthSq(m.column(1)), lengthSq(m.column(2))))); }

// xoshiro-class small PRNG for gameplay code
struct Random {
    u64 s = 0x853c49e6748fea9bull;
    explicit Random(u64 seed = 1) : s(seed * 0x9E3779B97F4A7C15ull + 0x632be59bd9b4e019ull) {}
    u32 next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return u32((s * 0x2545F4914F6CDD1Dull) >> 32); }
    f32 unit() { return f32(next() >> 8) * (1.f / 16777216.f); }
    f32 range(f32 a, f32 b) { return a + (b - a) * unit(); }
    i32 range(i32 a, i32 b) { return a + i32(next() % u32(b - a + 1)); } // inclusive
    float3 direction() { f32 z = range(-1.f, 1.f), a = range(0.f, 2 * kPi), r = std::sqrt(max(0.f, 1 - z * z)); return {r * std::cos(a), r * std::sin(a), z}; }
};
} // namespace core
