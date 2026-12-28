#include "base/math.h"

namespace core {
quat quatFromMatrix(const mat4& m) {
    f32 a = m[0][0], b = m[1][1], c = m[2][2], tr = a + b + c; quat q;
    if (tr > 0) { f32 s = std::sqrt(tr + 1) * 2; q = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, .25f * s}; }
    else if (a > b && a > c) { f32 s = std::sqrt(1 + a - b - c) * 2; q = {.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s}; }
    else if (b > c) { f32 s = std::sqrt(1 + b - a - c) * 2; q = {(m[0][1] + m[1][0]) / s, .25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s}; }
    else { f32 s = std::sqrt(1 + c - a - b) * 2; q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, .25f * s, (m[1][0] - m[0][1]) / s}; }
    return normalize(q);
}
void decomposeTRS(const mat4& m, float3& t, quat& q, float3& s) {
    t = m.position();
    float3 x = m.column(0), y = m.column(1), z = m.column(2);
    s = {length(x), length(y), length(z)};
    if (dot(cross(x, y), z) < 0) s.x = -s.x;
    mat4 r;
    for (int i = 0; i < 3; i++) r[i] = {x[i] / (s.x ? s.x : 1), y[i] / (s.y ? s.y : 1), z[i] / (s.z ? s.z : 1), 0};
    q = quatFromMatrix(r);
}
float3 toEuler(quat q) {
    // inverse of fromEuler (Y * X * Z)
    f32 sx = clamp(2 * (q.w * q.x - q.y * q.z), -1.f, 1.f);
    float3 e; e.x = std::asin(sx);
    if (std::fabs(sx) < .99999f) {
        e.y = std::atan2(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y));
        e.z = std::atan2(2 * (q.x * q.y + q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z));
    } else { e.y = std::atan2(-2 * (q.x * q.z - q.w * q.y), 1 - 2 * (q.y * q.y + q.z * q.z)); e.z = 0; }
    return e / kDeg;
}
quat lookRotation(float3 f, float3 up) {
    float3 z = -normalize(f); float3 x = cross(up, z);
    if (lengthSq(x) < 1e-8f) x = cross(float3(0, 0, 1), z);
    x = normalize(x); float3 y = cross(z, x);
    mat4 m; for (int i = 0; i < 3; i++) m[i] = {x[i], y[i], z[i], 0};
    return quatFromMatrix(m);
}
mat4 inverseAffine(const mat4& m) {
    float3 a = m.column(0), b = m.column(1), c = m.column(2), t = m.position();
    float3 r0 = cross(b, c), r1 = cross(c, a), r2 = cross(a, b);
    f32 det = dot(a, r0), id = det != 0 ? 1.f / det : 0.f;
    r0 *= id; r1 *= id; r2 *= id;
    mat4 o; o[0] = {r0, -dot(r0, t)}; o[1] = {r1, -dot(r1, t)}; o[2] = {r2, -dot(r2, t)};
    return o;
}
mat4 inverse(const mat4& mm) {
    const f32* m = &mm.r[0].x; f32 inv[16];
    f32 s0 = m[0] * m[5] - m[4] * m[1], s1 = m[0] * m[6] - m[4] * m[2], s2 = m[0] * m[7] - m[4] * m[3], s3 = m[1] * m[6] - m[5] * m[2], s4 = m[1] * m[7] - m[5] * m[3], s5 = m[2] * m[7] - m[6] * m[3];
    f32 c5 = m[10] * m[15] - m[14] * m[11], c4 = m[9] * m[15] - m[13] * m[11], c3 = m[9] * m[14] - m[13] * m[10], c2 = m[8] * m[15] - m[12] * m[11], c1 = m[8] * m[14] - m[12] * m[10], c0 = m[8] * m[13] - m[12] * m[9];
    f32 det = s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0, id = det != 0 ? 1.f / det : 0.f;
    inv[0] = (m[5] * c5 - m[6] * c4 + m[7] * c3) * id; inv[1] = (-m[1] * c5 + m[2] * c4 - m[3] * c3) * id; inv[2] = (m[13] * s5 - m[14] * s4 + m[15] * s3) * id; inv[3] = (-m[9] * s5 + m[10] * s4 - m[11] * s3) * id;
    inv[4] = (-m[4] * c5 + m[6] * c2 - m[7] * c1) * id; inv[5] = (m[0] * c5 - m[2] * c2 + m[3] * c1) * id; inv[6] = (-m[12] * s5 + m[14] * s2 - m[15] * s1) * id; inv[7] = (m[8] * s5 - m[10] * s2 + m[11] * s1) * id;
    inv[8] = (m[4] * c4 - m[5] * c2 + m[7] * c0) * id; inv[9] = (-m[0] * c4 + m[1] * c2 - m[3] * c0) * id; inv[10] = (m[12] * s4 - m[13] * s2 + m[15] * s0) * id; inv[11] = (-m[8] * s4 + m[9] * s2 - m[11] * s0) * id;
    inv[12] = (-m[4] * c3 + m[5] * c1 - m[6] * c0) * id; inv[13] = (m[0] * c3 - m[1] * c1 + m[2] * c0) * id; inv[14] = (-m[12] * s3 + m[13] * s1 - m[14] * s0) * id; inv[15] = (m[8] * s3 - m[9] * s1 + m[10] * s0) * id;
    mat4 o; memcpy(&o, inv, sizeof inv); return o;
}
} // namespace core
