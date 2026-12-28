// Block compression while a finished game loads: eight blocks side by side with AVX2, about fifty times as fast as the careful one of the editor and nearly as good.
// Finished games bring their pictures as JPEG files of a third of the size; this turns them into what the graphics card reads.
#include "assets/image.h"
#include "base/jobs.h"
#include <dxgiformat.h>
#include <immintrin.h>

namespace core {
namespace {
struct F { __m256 v; F() = default; F(__m256 x) : v(x) {} F(f32 x) : v(_mm256_set1_ps(x)) {} };
inline F operator+(F a, F b) { return _mm256_add_ps(a.v, b.v); } inline F operator-(F a, F b) { return _mm256_sub_ps(a.v, b.v); } inline F operator*(F a, F b) { return _mm256_mul_ps(a.v, b.v); } inline F operator/(F a, F b) { return _mm256_div_ps(a.v, b.v); }
inline F lo(F a, F b) { return _mm256_min_ps(a.v, b.v); } inline F hi(F a, F b) { return _mm256_max_ps(a.v, b.v); } inline F mad(F a, F b, F c) { return _mm256_fmadd_ps(a.v, b.v, c.v); } inline F nearest(F a) { return _mm256_round_ps(a.v, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC); } inline F down(F a) { return _mm256_floor_ps(a.v); }
inline F less(F a, F b) { return _mm256_cmp_ps(a.v, b.v, _CMP_LT_OQ); } inline F pick(F no, F yes, F m) { return _mm256_blendv_ps(no.v, yes.v, m.v); } inline F size(F a) { return _mm256_andnot_ps(_mm256_set1_ps(-0.f), a.v); } inline F limit(F a, f32 l, f32 h) { return lo(hi(a, l), h); }
inline __m256i whole(F a) { return _mm256_cvtps_epi32(a.v); }
struct Out { alignas(32) i32 v[8]; void set(F a) { _mm256_store_si256(reinterpret_cast<__m256i*>(v), whole(a)); } };

// BC7 mode 6: one line through the colours of a block, two ends with 7 bits and a common lowest bit each, 16 steps
struct Line { F q[2][4], p[2], index[16], error; };
void fitLine(const F px[16][4], const F ends[2][4], F opaque, Line& o) {
    static const __m256 w0 = _mm256_setr_ps(0, 4, 9, 13, 17, 21, 26, 30), w1 = _mm256_setr_ps(34, 38, 43, 47, 51, 55, 60, 64); F e[2][4];
    for (int k = 0; k < 2; k++) {
        F best[4], sum[2]; F q[2][4]; for (int p = 0; p < 2; p++) { sum[p] = 0.f; for (int c = 0; c < 4; c++) { q[p][c] = limit(nearest((ends[k][c] - F(f32(p))) * .5f), 0, 127); const F d = mad(q[p][c], 2.f, F(f32(p))) - ends[k][c]; sum[p] = mad(d, d, sum[p]); } }
        const F one = _mm256_or_ps(less(sum[1], sum[0]).v, opaque.v); o.p[k] = pick(0.f, 1.f, one); for (int c = 0; c < 4; c++) { best[c] = pick(q[0][c], q[1][c], one); if (c == 3) best[c] = pick(best[c], 127.f, opaque); o.q[k][c] = best[c]; e[k][c] = mad(best[c], 2.f, o.p[k]); }
    }
    F d[4], dd = 1e-6f; for (int c = 0; c < 4; c++) { d[c] = e[1][c] - e[0][c]; dd = mad(d[c], d[c], dd); } const F k = F(15.f) / dd; o.error = 0.f;
    for (int i = 0; i < 16; i++) {
        F t = 0.f; for (int c = 0; c < 4; c++) t = mad(px[i][c] - e[0][c], d[c], t); const F n = nearest(limit(t * k, 0, 15)); o.index[i] = n; const __m256i ni = whole(n); const F w = _mm256_blendv_ps(_mm256_permutevar8x32_ps(w0, ni), _mm256_permutevar8x32_ps(w1, ni), _mm256_castsi256_ps(_mm256_slli_epi32(ni, 28))); const F f = w * (1 / 64.f);
        for (int c = 0; c < 4; c++) { const F x = down(mad(d[c], f, e[0][c]) + .5f) - px[i][c]; o.error = mad(x, x, o.error); }
    }
}
void eightBc7(const F px[16][4], u8* out) {
    F mean[4], low[4], high[4]; for (int c = 0; c < 4; c++) { mean[c] = 0.f; low[c] = 255.f; high[c] = 0.f; for (int i = 0; i < 16; i++) mean[c] = mean[c] + px[i][c], low[c] = lo(low[c], px[i][c]), high[c] = hi(high[c], px[i][c]); mean[c] = mean[c] * (1 / 16.f); } const F opaque = less(254.5f, low[3]);
    F cov[4][4]; for (int a = 0; a < 4; a++) for (int b = a; b < 4; b++) { F s = 0.f; for (int i = 0; i < 16; i++) s = mad(px[i][a] - mean[a], px[i][b] - mean[b], s); cov[a][b] = cov[b][a] = s; }
    F v[4], most = cov[0][0]; for (int c = 0; c < 4; c++) v[c] = cov[0][c]; for (int a = 1; a < 4; a++) { const F m = less(most, cov[a][a]); most = pick(most, cov[a][a], m); for (int c = 0; c < 4; c++) v[c] = pick(v[c], cov[a][c], m); }
    for (int n = 0; n < 4; n++) { F top = 1e-6f; for (int c = 0; c < 4; c++) top = hi(top, size(v[c])); const F k = F(1.f) / top; F q[4]; for (int c = 0; c < 4; c++) v[c] = v[c] * k; for (int a = 0; a < 4; a++) { q[a] = 0.f; for (int c = 0; c < 4; c++) q[a] = mad(cov[a][c], v[c], q[a]); } for (int c = 0; c < 4; c++) v[c] = q[c]; }
    F ll = 1e-6f; for (int c = 0; c < 4; c++) ll = mad(v[c], v[c], ll); const F il = F(1.f) / ll; F t0 = 1e9f, t1 = -1e9f; for (int i = 0; i < 16; i++) { F t = 0.f; for (int c = 0; c < 4; c++) t = mad(px[i][c] - mean[c], v[c], t); t = t * il; t0 = lo(t0, t); t1 = hi(t1, t); }
    F ends[2][4]; for (int c = 0; c < 4; c++) { ends[0][c] = limit(mad(v[c], t0, mean[c]), 0, 255); ends[1][c] = limit(mad(v[c], t1, mean[c]), 0, 255); } Line best; fitLine(px, ends, opaque, best);
    for (int n = 0; n < 2; n++) { // the best ends for the steps that were chosen
        F aa = 0.f, ab = 0.f, bb = 0.f, ax[4] = {0.f, 0.f, 0.f, 0.f}, bx[4] = {0.f, 0.f, 0.f, 0.f}; for (int i = 0; i < 16; i++) { const F b = best.index[i] * (1 / 15.f), a = F(1.f) - b; aa = mad(a, a, aa); ab = mad(a, b, ab); bb = mad(b, b, bb); for (int c = 0; c < 4; c++) ax[c] = mad(a, px[i][c], ax[c]), bx[c] = mad(b, px[i][c], bx[c]); }
        const F det = aa * bb - ab * ab, flat = less(det, 1e-3f), k = F(1.f) / hi(det, 1e-3f); for (int c = 0; c < 4; c++) { ends[0][c] = pick(limit((ax[c] * bb - bx[c] * ab) * k, 0, 255), mean[c], flat); ends[1][c] = pick(limit((bx[c] * aa - ax[c] * ab) * k, 0, 255), mean[c], flat); }
        Line l; fitLine(px, ends, opaque, l); const F m = less(l.error, best.error); best.error = pick(best.error, l.error, m); for (int e = 0; e < 2; e++) { best.p[e] = pick(best.p[e], l.p[e], m); for (int c = 0; c < 4; c++) best.q[e][c] = pick(best.q[e][c], l.q[e][c], m); } for (int i = 0; i < 16; i++) best.index[i] = pick(best.index[i], l.index[i], m);
    }
    Out q[2][4], p[2], ix[16]; for (int e = 0; e < 2; e++) { p[e].set(best.p[e]); for (int c = 0; c < 4; c++) q[e][c].set(best.q[e][c]); } for (int i = 0; i < 16; i++) ix[i].set(best.index[i]);
    for (int b = 0; b < 8; b++, out += 16) { // the first step has to be below 8, else the line is turned around
        const int s = ix[0].v[b] >> 3; u64 a = 64, h = u64(p[!s].v[b]); for (int c = 0; c < 4; c++) a |= u64(q[s][c].v[b]) << (7 + c * 14) | u64(q[!s][c].v[b]) << (14 + c * 14); a |= u64(p[s].v[b]) << 63; const u64 turn = s ? 15 : 0; h |= (u64(ix[0].v[b]) ^ turn) << 1; for (int i = 1; i < 16; i++) h |= (u64(ix[i].v[b]) ^ turn) << (i * 4); memcpy(out, &a, 8); memcpy(out + 8, &h, 8);
    }
}
// One channel of BC5: two ends with 8 bits, 8 steps
void eightBc4(const F px[16][4], int c, u8* out) {
    F low = 255.f, high = 0.f; for (int i = 0; i < 16; i++) low = lo(low, px[i][c]), high = hi(high, px[i][c]); F index[16], error = 1e9f, a = high, b = low;
    for (int n = 0; n < 3; n++) {
        const F top = nearest(limit(high, 0, 255)), bottom = nearest(limit(low, 0, 255)), d = top - bottom, k = F(7.f) / hi(d, .5f); F ix[16], e = 0.f; for (int i = 0; i < 16; i++) { ix[i] = nearest(limit((top - px[i][c]) * k, 0, 7)); const F x = top - ix[i] * d * (1 / 7.f) - px[i][c]; e = mad(x, x, e); }
        const F m = less(e, error); error = pick(error, e, m); a = pick(a, top, m); b = pick(b, bottom, m); for (int i = 0; i < 16; i++) index[i] = pick(n ? index[i] : ix[i], ix[i], m); if (n == 2) break;
        F aa = 0.f, ab = 0.f, bb = 0.f, ax = 0.f, bx = 0.f; for (int i = 0; i < 16; i++) { const F w = index[i] * (1 / 7.f), v = F(1.f) - w; aa = mad(v, v, aa); ab = mad(v, w, ab); bb = mad(w, w, bb); ax = mad(v, px[i][c], ax); bx = mad(w, px[i][c], bx); } const F det = aa * bb - ab * ab, flat = less(det, 1e-3f), q = F(1.f) / hi(det, 1e-3f); high = pick((ax * bb - bx * ab) * q, a, flat); low = pick((bx * aa - ax * ab) * q, b, flat); const F s = hi(high, low); low = lo(high, low); high = s;
    }
    Out oa, ob, ix[16]; oa.set(a); ob.set(b); for (int i = 0; i < 16; i++) ix[i].set(index[i]);
    for (int k = 0; k < 8; k++, out += 16) { u64 v = u64(oa.v[k]) | u64(ob.v[k]) << 8; if (oa.v[k] > ob.v[k]) for (int i = 0; i < 16; i++) { const int n = ix[i].v[k]; v |= u64(n == 0 ? 0 : n == 7 ? 1 : n + 1) << (16 + i * 3); } memcpy(out, &v, 8); }
}
} // namespace

void compressFast(const Image& s, u32 format, u8* out) {
    const u32 bw = (s.width + 3) / 4, bh = (s.height + 3) / 4; const __m256i at = _mm256_setr_epi32(0, 4, 8, 12, 16, 20, 24, 28), low = _mm256_set1_epi32(255);
    jobs::parallelFor(bh, 8, [&](u32 by) {
        for (u32 bx = 0; bx < bw; bx += 8) {
            const u32 n = min(bw - bx, 8u); F px[16][4]; u32 edge[4][32]; const bool inside = n == 8 && (bx + 8) * 4 <= s.width && (by + 1) * 4 <= s.height; if (!inside) for (u32 j = 0; j < 4; j++) for (u32 i = 0; i < 32; i++) memcpy(&edge[j][i], s.pixels.data() + (size_t(min(by * 4 + j, s.height - 1)) * s.width + min(bx * 4 + i, s.width - 1)) * 4, 4);
            for (u32 j = 0; j < 4; j++) { const int* row = inside ? reinterpret_cast<const int*>(s.pixels.data() + (size_t(by * 4 + j) * s.width + bx * 4) * 4) : reinterpret_cast<const int*>(edge[j]); for (u32 i = 0; i < 4; i++) { const __m256i v = _mm256_i32gather_epi32(row + i, at, 4); px[j * 4 + i][0] = _mm256_cvtepi32_ps(_mm256_and_si256(v, low)); px[j * 4 + i][1] = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(v, 8), low)); px[j * 4 + i][2] = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(v, 16), low)); px[j * 4 + i][3] = _mm256_cvtepi32_ps(_mm256_srli_epi32(v, 24)); } }
            u8 t[136]; if (format == DXGI_FORMAT_BC5_UNORM) { eightBc4(px, 0, t); eightBc4(px, 1, t + 8); } else eightBc7(px, t); memcpy(out + (size_t(by) * bw + bx) * 16, t, size_t(n) * 16);
        }
    });
}
} // namespace core
