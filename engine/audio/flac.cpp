// WAV to FLAC for finished games: about half the size, and not one sample is different.
#include "audio/flac.h"
#include "base/jobs.h"
#include <array>

namespace core::audio_files {
namespace {
struct Bits { vector<u8> b; u64 hold = 0; u32 n = 0;
    void put(u64 v, u32 count) { while (count > 24) { count -= 24; put(v >> count & 0xFFFFFF, 24); } hold = hold << count | (v & ((1ull << count) - 1)); n += count; while (n >= 8) { n -= 8; b.push_back(u8(hold >> n)); } }
    void flush() { if (n) put(0, 8 - n); } };
u8 crc8(const u8* p, size_t n) { u8 c = 0; while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = u8(c & 128 ? c << 1 ^ 7 : c << 1); } return c; }
u16 crc16(const u8* p, size_t n) { static const auto t = [] { std::array<u16, 256> a; for (u32 i = 0; i < 256; i++) { u16 c = u16(i << 8); for (int k = 0; k < 8; k++) c = u16(c & 0x8000 ? c << 1 ^ 0x8005 : c << 1); a[i] = c; } return a; }(); u16 c = 0; while (n--) c = u16(c << 8 ^ t[(c >> 8 ^ *p++) & 255]); return c; }
struct Channel { vector<i32> r; u32 order = 0, parts = 0, bits = 0; vector<u8> k; u64 cost = ~0ull; }; // what is left after guessing every sample from the ones before it
Channel plan(const i32* s, u32 n, u32 bits) {
    Channel best; vector<i32> d(s, s + n); for (u32 order = 0; order <= 4 && order < n; order++) {
        if (order) for (u32 i = n; i-- > order;) d[i] -= d[i - 1]; Channel c; c.order = order; c.bits = bits; c.cost = ~0ull;
        for (u32 parts = 0; parts <= 6 && (n >> parts) > order && (n & ((1u << parts) - 1)) == 0; parts++) { u64 cost = order * bits + 6; vector<u8> ks; for (u32 q = 0; q < 1u << parts; q++) { const u32 a = q ? q * (n >> parts) : order, e = (q + 1) * (n >> parts); u64 sum = 0; for (u32 i = a; i < e; i++) sum += u32(d[i] << 1 ^ d[i] >> 31); u32 k = 0; while (k < 14 && (u64(e - a) << k) < sum) k++; u64 least = ~0ull; u32 bk = 0; for (u32 t = k > 1 ? k - 2 : 0; t <= min(k + 1, 14u); t++) { u64 x = 0; for (u32 i = a; i < e; i++) x += u32(d[i] << 1 ^ d[i] >> 31) >> t; x += u64(e - a) * (t + 1); if (x < least) least = x, bk = t; } cost += least + 4; ks.push_back(u8(bk)); } if (cost < c.cost) c.cost = cost, c.parts = parts, c.k = ks; }
        if (c.cost < best.cost) { c.r.assign(d.begin(), d.end()); best = std::move(c); }
    } return best;
}
void write(Bits& o, const Channel& c, const i32* s, u32 n) {
    o.put(0, 1); o.put(8 | c.order, 6); o.put(0, 1); for (u32 i = 0; i < c.order; i++) o.put(u64(i64(s[i])), c.bits); o.put(0, 2); o.put(c.parts, 4);
    for (u32 q = 0; q < 1u << c.parts; q++) { const u32 a = q ? q * (n >> c.parts) : c.order, e = (q + 1) * (n >> c.parts), k = c.k[q]; o.put(k, 4); for (u32 i = a; i < e; i++) { const u32 v = u32(c.r[i] << 1 ^ c.r[i] >> 31); u32 z = v >> k; while (z > 23) o.put(0, 24), z -= 24; o.put(1, z + 1); if (k) o.put(v, k); } }
}
} // namespace

bool toFlac(span<const u8> wav, vector<u8>& out) {
    if (wav.size() < 44 || memcmp(wav.data(), "RIFF", 4) || memcmp(wav.data() + 8, "WAVE", 4)) return false; const u8 *fmt = nullptr, *data = nullptr; size_t bytes = 0; for (size_t at = 12; at + 8 <= wav.size();) { u32 n; memcpy(&n, wav.data() + at + 4, 4); if (!memcmp(wav.data() + at, "smpl", 4)) return false; /* loop points would be lost */ if (!memcmp(wav.data() + at, "fmt ", 4) && n >= 16) fmt = wav.data() + at + 8; else if (!memcmp(wav.data() + at, "data", 4)) { data = wav.data() + at + 8; bytes = min<size_t>(n, wav.size() - at - 8); } at += 8 + size_t(n) + (n & 1); }
    if (!fmt || !data) return false; u16 tag, ch, bits; u32 rate; memcpy(&tag, fmt, 2); memcpy(&ch, fmt + 2, 2); memcpy(&rate, fmt + 4, 4); memcpy(&bits, fmt + 14, 2); if (tag != 1 || bits != 16 || ch < 1 || ch > 2 || !rate || rate >= 1u << 20) return false;
    const u32 B = 4096; const u64 frames = bytes / (ch * 2u); if (frames < 64) return false; const i16* pcm = reinterpret_cast<const i16*>(data); const u32 blocks = u32((frames + B - 1) / B); vector<vector<u8>> done(blocks);
    jobs::parallelFor(blocks, 8, [&](u32 k) {
        const u32 n = u32(min<u64>(B, frames - u64(k) * B)); const i16* p = pcm + u64(k) * B * ch; vector<i32> s[4]; for (u32 c = 0; c < ch; c++) { s[c].resize(n); for (u32 i = 0; i < n; i++) s[c][i] = p[i * ch + c]; } Channel a = plan(s[0].data(), n, 16), b, m, d; u32 mode = ch - 1; const vector<i32>*x = &s[0], *y = &s[1]; Channel *ca = &a, *cb = &b;
        if (ch == 2) { s[2].resize(n); s[3].resize(n); for (u32 i = 0; i < n; i++) s[2][i] = (s[0][i] + s[1][i]) >> 1, s[3][i] = s[0][i] - s[1][i]; b = plan(s[1].data(), n, 16); m = plan(s[2].data(), n, 16); d = plan(s[3].data(), n, 17); const u64 cost[4] = {a.cost + b.cost, a.cost + d.cost, d.cost + b.cost, m.cost + d.cost}; const u32 w = u32(std::min_element(cost, cost + 4) - cost); if (w == 1) mode = 8, y = &s[3], cb = &d; if (w == 2) mode = 9, x = &s[3], ca = &d; if (w == 3) mode = 10, x = &s[2], y = &s[3], ca = &m, cb = &d; }
        Bits o; o.put(0x3FFE, 14); o.put(0, 2); o.put(n == B ? 12 : 7, 4); o.put(0, 4); o.put(mode, 4); o.put(0, 4); if (k < 0x80) o.put(k, 8); else { u32 more = k < 0x800 ? 1 : k < 0x10000 ? 2 : k < 0x200000 ? 3 : 4; o.put((0xFF00u >> (more + 1) & 0xFF) | k >> (more * 6), 8); while (more--) o.put(0x80 | (k >> (more * 6) & 63), 8); } if (n != B) o.put(n - 1, 16); o.put(crc8(o.b.data(), o.b.size()), 8);
        write(o, *ca, x->data(), n); if (ch == 2) write(o, *cb, y->data(), n); o.flush(); const u16 c = crc16(o.b.data(), o.b.size()); o.put(c, 16); done[k] = std::move(o.b);
    });
    Bits h; for (char c : {'f', 'L', 'a', 'C'}) h.put(u8(c), 8); h.put(0x80, 8); h.put(34, 24); h.put(B, 16); h.put(B, 16); h.put(0, 24); h.put(0, 24); h.put(rate, 20); h.put(ch - 1, 3); h.put(15, 5); h.put(frames >> 24, 12); h.put(frames & 0xFFFFFF, 24); for (int i = 0; i < 16; i++) h.put(0, 8); out = std::move(h.b); for (auto& b : done) out.insert(out.end(), b.begin(), b.end()); return true;
}
} // namespace core::audio_files
