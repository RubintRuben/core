// Core Engine - what a room answers. The rays find out how much of a sound comes back, when, from where and in which colour (Echo). That becomes a response, and everything that sounds in the room is folded with it.
#pragma once
#include "audio/dsp.h"

namespace core::dsp {
constexpr int kBands = 4; /* below 350 Hz, 1.4 kHz, 5 kHz and above */ constexpr u32 kNear = 128, kFar = 2048, kNearParts = kFar / kNear, kFarParts = 96, kBin = 256; /* samples: 5.3 ms */ constexpr u32 kResponse = kFar * (kFarParts + 1), kBins = kResponse / kBin; // 4.1 s
struct Spike { f32 delay, left, right, tone, rough; }; // a flat wall that mirrors the sound. Seconds, level at each ear, low pass, 0 = like glass to 1 = all of it smeared
struct Echo { f32 e[kBands][kBins][2] = {}; vector<Spike> spikes; }; // energy per bin, band and ear. 1 = the sound itself, heard from one metre away

// Fourier transform of N complex numbers, real and imaginary parts apart so that the compiler can use wide registers
template <u32 N> struct Fourier {
    f32 c[N], s[N]; Fourier() { u32 at = 0; for (u32 l = N / 2; l >= 1; l /= 2) for (u32 j = 0; j < l; j++, at++) { const f64 a = -kPi * f64(j) / f64(l); c[at] = f32(std::cos(a)); s[at] = f32(std::sin(a)); } }
    static const Fourier& get() { static const Fourier f; return f; }
    void run(f32* re, f32* im) const { // the inverse is the same with both parts swapped
        alignas(32) f32 tr[N], ti[N]; f32 *xr = re, *xi = im, *yr = tr, *yi = ti; u32 at = 0;
        for (u32 l = N / 2, m = 1; l >= 1; l /= 2, m *= 2) {
            for (u32 j = 0; j < l; j++, at++) { const f32 wr = c[at], wi = s[at]; const f32 *__restrict ar = xr + j * m, *__restrict ai = xi + j * m, *__restrict br = xr + (j + l) * m, *__restrict bi = xi + (j + l) * m; f32 *__restrict pr = yr + 2 * j * m, *__restrict pi = yi + 2 * j * m, *__restrict qr = pr + m, *__restrict qi = pi + m; for (u32 k = 0; k < m; k++) { const f32 dr = ar[k] - br[k], di = ai[k] - bi[k]; pr[k] = ar[k] + br[k]; pi[k] = ai[k] + bi[k]; qr[k] = dr * wr - di * wi; qi[k] = dr * wi + di * wr; } }
            std::swap(xr, yr); std::swap(xi, yi);
        }
        if (xr != re) { memcpy(re, xr, sizeof tr); memcpy(im, xi, sizeof ti); }
    }
};
template <u32 N> struct Spectrum { alignas(32) f32 re[N], im[N]; void clear() { memset(this, 0, sizeof *this); } void add(const Spectrum& a, const Spectrum& b) { const f32 *__restrict ar = a.re, *__restrict ai = a.im, *__restrict br = b.re, *__restrict bi = b.im; f32 *__restrict r = re, *__restrict i = im; for (u32 k = 0; k < N; k++) { r[k] += ar[k] * br[k] - ai[k] * bi[k]; i[k] += ar[k] * bi[k] + ai[k] * br[k]; } } };

struct Response { u32 length = 0; /* samples */ vector<Spectrum<kNear * 2>> first; vector<Spectrum<kFar * 2>> rest; }; // both ears at once: left is the real part, right the imaginary one

// Noise that is the same in every response, split into bands which add up to white again
struct Hiss { vector<f32> v[kBands][2]; Hiss() {
    u32 s = 7; auto next = [&] { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return f32(s >> 8) / 16777216.f; }; const f32 hz[3] = {350, 1400, 5000}; f32 a[3]; for (int i = 0; i < 3; i++) a[i] = 1 - std::exp(-2 * kPi * hz[i] / kRate);
    for (int ear = 0; ear < 2; ear++) { for (auto& b : v) b[ear].resize(kResponse); f32 low[3][2] = {}; for (u32 i = 0; i < kResponse; i++) { f32 x = (next() + next() + next() + next() - 2) * 1.7320508f; for (int b = 0; b < 3; b++) { f32 &p = low[b][0], &q = low[b][1]; p += (x - p) * a[b]; q += (p - q) * a[b]; v[b][ear][i] = q; x -= q; } v[3][ear][i] = x; } } }
    static const Hiss& get() { static const Hiss h; return h; } };

inline std::unique_ptr<Response> respond(const Echo& in) { // a few milliseconds of work: runs in the background
    f64 total = 0, left = 0; u32 bins = 0; for (auto& b : in.e) for (auto& k : b) total += k[0] + k[1]; for (auto& s : in.spikes) { total += s.left * s.left + s.right * s.right; bins = max(bins, u32(s.delay * kRate) / kBin + 3); } auto out = std::make_unique<Response>(); if (total < 1e-9) return out; for (u32 k = kBins; k-- > 0;) { for (auto& b : in.e) left += b[k][0] + b[k][1]; if (left > total * 3e-7) { bins = max(bins, k + 2); break; } } bins = min(bins, kBins);
    const Hiss& h = Hiss::get(); const u32 n = bins * kBin; vector<f32> y[2]; for (int ear = 0; ear < 2; ear++) { auto& o = y[ear]; o.resize(n); for (int b = 0; b < kBands; b++) { auto g = [&](int k) { return k < 0 || k >= int(bins) ? 0.f : std::sqrt(in.e[b][k][ear] / kBin); }; const f32* w = h.v[b][ear].data(); for (int k = 0; k < int(bins); k++) { const f32 now = g(k), from = k ? (g(k - 1) + now) * .5f : now, to = (g(k + 1) + now) * .5f; f32* q = &o[k * kBin]; const f32* x = w + k * kBin; const f32 d = (to - from) / kBin; for (u32 i = 0; i < kBin; i++) q[i] += x[i] * (from + d * f32(i)); } } }
    for (auto& s : in.spikes) for (int ear = 0; ear < 2; ear++) { const f32 g = ear ? s.right : s.left, at = max(s.delay * kRate, f32(kNear)); const u32 i = u32(at); const f32 t = at - f32(i), *x = h.v[1][ear].data() + i % 40000, *x3 = h.v[2][ear].data() + i % 40000; f32 low = 0; const f32 wide = 50 + 200 * s.rough, hiss = std::sqrt(s.rough * 2 / wide) * 1.6f, clean = std::sqrt(1 - s.rough); for (u32 k = 0; k < 1200 && i + k < n; k++) { low += ((k == 0 ? 1 - t : k == 1 ? t : 0) - low) * s.tone; y[ear][i + k] += g * (low * clean + (x[k] + x3[k]) * std::exp(-f32(k) / wide) * hiss); } } // no wall is perfectly flat: a little hiss follows each mirror image
    const u32 fade = min(n, 2048u); for (auto& o : y) for (u32 i = 0; i < fade; i++) o[n - 1 - i] *= f32(i) / f32(fade); out->length = n; auto fill = [&](auto& parts, u32 size, u32 count, u32 late, auto& fourier) { for (u32 p = 0; p < count; p++) { const u32 from = size * (p + 1) + late; /* a piece can only answer once it is complete */ if (from >= n) break; parts.emplace_back(); auto& s = parts.back(); s.clear(); const u32 m = min(size, n - from); const f32 k = 1.f / f32(size * 2); for (u32 i = 0; i < m; i++) { s.re[i] = y[0][from + i] * k; s.im[i] = y[1][from + i] * k; } fourier.run(s.re, s.im); } };
    out->first.reserve(kNearParts); out->rest.reserve(bins * kBin / kFar + 1); fill(out->first, kNear, kNearParts, 0, Fourier<kNear * 2>::get()); fill(out->rest, kFar, kFarParts, kNear, Fourier<kFar * 2>::get()); return out;
}

// Folds the sound with the response: the first 43 ms in small pieces without delay, the rest in large ones. A new response fades in over 43 ms
struct Rooms { ma_node_base base; std::atomic<Response*> next{nullptr}, done{nullptr}; std::atomic<bool> wipe{false}; Response *now = new Response, *old = nullptr; bool fading = false;
    vector<Spectrum<kNear * 2>> near_; vector<Spectrum<kFar * 2>> far_; vector<f32> past; vector<f32> tail; f32 ahead[kNear * 2] = {}; u32 fill = 0, step = 0, nearAt = 0, farAt = 0; u64 quiet = 1u << 30; Spectrum<kNear * 2> a; Spectrum<kFar * 2> b; f32 deep[3] = {}; static constexpr f32 kDeep = .0165f; /* 125 Hz: below that windows, doors and thin walls let the sound out, and a long deep hum would remain */
    Rooms() : near_(kNearParts), far_(kFarParts), past(kFar * 2), tail(kFar * 2) { reset(); Fourier<kNear * 2>::get(); Fourier<kFar * 2>::get(); } ~Rooms() { delete now; delete old; delete next.load(); delete done.load(); }
    void reset() { for (auto& s : near_) s.clear(); for (auto& s : far_) s.clear(); std::fill(past.begin(), past.end(), 0.f); std::fill(tail.begin(), tail.end(), 0.f); memset(ahead, 0, sizeof ahead); fill = step = 0; quiet = 1u << 30; }
    void set(std::unique_ptr<Response> r) { delete done.exchange(nullptr); delete next.exchange(r.release()); } // from the game
    template <u32 N, class V> static void fold(Spectrum<N>& o, const V& parts, const vector<Spectrum<N>>& ring, u32 at) { o.clear(); const u32 n = u32(ring.size()); for (u32 p = 0; p < u32(parts.size()); p++) o.add(ring[(at + n - p) % n], parts[p]); Fourier<N>::get().run(o.im, o.re); }
    void block() { // kNear new samples are at the end of `past` for this step
        const f32* x = &past[kFar + step * kNear]; Spectrum<kNear * 2>& s = near_[nearAt = (nearAt + 1) % kNearParts]; memcpy(s.re, x - kNear, sizeof s.re); memset(s.im, 0, sizeof s.im); Fourier<kNear * 2>::get().run(s.re, s.im); const f32* t = &tail[step * kNear * 2];
        fold(a, now->first, near_, nearAt); for (u32 i = 0; i < kNear; i++) { const f32 k = fading ? (f32(step * kNear + i) + .5f) / kFar : 1; ahead[i * 2] = a.re[kNear + i] * k; ahead[i * 2 + 1] = a.im[kNear + i] * k; } if (fading) { fold(a, old->first, near_, nearAt); for (u32 i = 0; i < kNear; i++) { const f32 k = 1 - (f32(step * kNear + i) + .5f) / kFar; ahead[i * 2] += a.re[kNear + i] * k; ahead[i * 2 + 1] += a.im[kNear + i] * k; } } for (u32 i = 0; i < kNear * 2; i++) ahead[i] += t[i];
        if (++step < kFar / kNear) return; step = 0; if (old && !done.load()) { done = old; old = nullptr; } Response* fresh = old ? nullptr : next.exchange(nullptr); fading = fresh != nullptr; if (fresh) { old = now; now = fresh; }
        Spectrum<kFar * 2>& f = far_[farAt = (farAt + 1) % kFarParts]; memcpy(f.re, past.data(), sizeof f.re); memset(f.im, 0, sizeof f.im); Fourier<kFar * 2>::get().run(f.re, f.im); memcpy(past.data(), &past[kFar], kFar * 4); std::fill(tail.begin(), tail.end(), 0.f);
        { fold(b, now->rest, far_, farAt); for (u32 i = 0; i < kFar; i++) { const f32 k = fresh ? (f32(i) + .5f) / kFar : 1; tail[i * 2] = b.re[kFar + i] * k; tail[i * 2 + 1] = b.im[kFar + i] * k; } } if (fresh) { fold(b, old->rest, far_, farAt); for (u32 i = 0; i < kFar; i++) { const f32 k = 1 - (f32(i) + .5f) / kFar; tail[i * 2] += b.re[kFar + i] * k; tail[i * 2 + 1] += b.im[kFar + i] * k; } }
    }
    void process(const f32* x, f32* y, u32 n) {
        if (wipe.exchange(false)) reset(); f32 loud = 0; for (u32 i = 0; i < n; i++) loud = max(loud, std::fabs(x[i])); if (loud > 1e-6f) quiet = 0; else quiet += n;
        if (quiet > kResponse + kFar * 3) { fading = false; if (Response* r = next.exchange(nullptr)) { if (done.load()) { delete next.exchange(r); } else { done = now; now = r; } } memset(y, 0, n * 8); return; } // nobody has made a sound for longer than any echo lasts
        for (u32 i = 0; i < n; i++) { y[i * 2] = ahead[fill * 2]; y[i * 2 + 1] = ahead[fill * 2 + 1]; { f32 v = x[i]; for (f32& l : deep) { l += (v - l) * kDeep; v -= l; } past[kFar + step * kNear + fill] = v; } if (++fill == kNear) { fill = 0; block(); } }
    }
};
inline void roomsProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Rooms*>(n)->process(in[0], out[0], min(*a, *b)); }
inline ma_node_vtable s_rooms{roomsProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};
} // namespace core::dsp
