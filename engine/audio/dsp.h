// Core Engine - the signal processing of the mixer: one node per voice, one per bus, a reverb and a limiter. Runs on the audio thread.
#pragma once
#include "base/base.h"
#include "base/math.h"
#include <atomic>
#pragma warning(push, 0)
#include "miniaudio.h"
#pragma warning(pop)

namespace core::dsp {
constexpr f32 kRate = 48000; constexpr u32 kBlock = 64, kDelay = 1 << 15; /* samples a voice remembers: 0.68 s, 234 m of air */ constexpr int kTaps = 4;
inline f32 pole(f32 hz) { return hz >= 19500 ? 1.f : 1 - std::exp(-2 * kPi * hz / kRate); } // coefficient of a one pole low pass
struct Shared { std::atomic_flag busy = ATOMIC_FLAG_INIT; bool grab() { return !busy.test_and_set(std::memory_order_acquire); } void lock() { while (!grab()) _mm_pause(); } void unlock() { busy.clear(std::memory_order_release); } };
template <class P> struct Node { ma_node_base base; Shared lock; P pending, goal, now; bool fresh = true;
    void set(const P& p) { lock.lock(); pending = p; lock.unlock(); } bool fetch() { if (lock.grab()) { goal = pending; lock.unlock(); } return std::exchange(fresh, false); } };
inline bool attach(ma_node_graph* g, void* node, const ma_node_vtable* v, std::initializer_list<u32> in, std::initializer_list<u32> out) { ma_node_config c = ma_node_config_init(); c.vtable = v; c.pInputChannels = in.begin(); c.pOutputChannels = out.begin(); return ma_node_init(g, &c, nullptr, static_cast<ma_node*>(node)) == MA_SUCCESS; }

// ---- a voice: every ear hears the sound with its own delay, level and tone; plus echoes from walls and a feed for the reverb ----
struct Ear { f32 delay = 0, gain = 0, tone = 1; }; struct Tap { f32 delay = 0, left = 0, right = 0, tone = 1; };
struct VoiceParams { bool flat = false; f32 volume = 1; Ear ear[2]; Tap tap[kTaps]; f32 send = 0, sendTone = 1; };
struct Voice : Node<VoiceParams> {
    vector<f32> line; u32 at = 0; f32 low[2][2] = {}, tapLow[kTaps] = {}, sendLow = 0; Voice() : line(kDelay) {} void clear() { std::fill(line.begin(), line.end(), 0.f); at = 0; memset(low, 0, sizeof low); memset(tapLow, 0, sizeof tapLow); sendLow = 0; fresh = true; now = {}; }
    f32 read(f32 delay) const { const f32 d = clamp(delay, 0.f, f32(kDelay - 4)); const u32 i = u32(d); const f32 t = d - f32(i); return line[(at - i) & (kDelay - 1)] * (1 - t) + line[(at - i - 1) & (kDelay - 1)] * t; }
    // A delay glides (that is the Doppler effect), but fades out and in again when it has to jump
    static void seek(f32& delay, f32 goal, f32 limit, f32 loudness, bool& mute) { mute = std::fabs(goal - delay) > limit; if (mute) { if (loudness < 1e-3f) { delay = goal; mute = false; } } }
    void process(const f32* x, f32* y, f32* s, u32 n) {
        if (fetch()) { now = goal; now.volume = goal.flat ? goal.volume : 0; for (auto& e : now.ear) e.gain = 0; for (auto& t : now.tap) t.left = t.right = 0; } const VoiceParams& g = goal; memset(s, 0, n * 4);
        for (u32 b = 0; b < n; b += kBlock) {
            const u32 m = min(kBlock, n - b); const f32 k = 1 - std::exp(-f32(m) / (kRate * .012f)), slow = 1 - std::exp(-f32(m) / (kRate * .06f)), inv = 1.f / f32(m); f32* o = y + b * 2; const f32* in = x + b * 2;
            if (g.flat) { f32 v = now.volume; const f32 d = (g.volume - v) * k * inv; for (u32 i = 0; i < m; i++) { v += d; o[i * 2] = in[i * 2] * v; o[i * 2 + 1] = in[i * 2 + 1] * v; } now.volume = v; continue; }
            const u32 start = at; for (u32 i = 0; i < m; i++) line[(start + i) & (kDelay - 1)] = (in[i * 2] + in[i * 2 + 1]) * .5f; memset(o, 0, m * 8); bool mute;
            for (int c = 0; c < 2; c++) { Ear& e = now.ear[c]; const Ear& t = g.ear[c]; seek(e.delay, t.delay, 3000, e.gain, mute); const f32 dd = mute ? 0 : (t.delay - e.delay) * slow * inv, dg = ((mute ? 0 : t.gain) - e.gain) * k * inv; e.tone += (t.tone - e.tone) * k; f32 p = low[c][0], q = low[c][1]; at = start; for (u32 i = 0; i < m; i++, at++) { e.delay += dd; e.gain += dg; p += (read(e.delay) - p) * e.tone; q += (p - q) * e.tone; o[i * 2 + c] += q * e.gain; } low[c][0] = p; low[c][1] = q; }
            for (int c = 0; c < kTaps; c++) { Tap& e = now.tap[c]; const Tap& t = g.tap[c]; const f32 loud = max(e.left, e.right); if (loud < 1e-4f && max(t.left, t.right) < 1e-4f) { e = t; e.left = e.right = 0; continue; } seek(e.delay, t.delay, 300, loud, mute); const f32 dd = mute ? 0 : (t.delay - e.delay) * slow * inv, dl = ((mute ? 0 : t.left) - e.left) * k * inv, dr = ((mute ? 0 : t.right) - e.right) * k * inv; e.tone += (t.tone - e.tone) * k; f32 p = tapLow[c]; at = start; for (u32 i = 0; i < m; i++, at++) { e.delay += dd; e.left += dl; e.right += dr; p += (read(e.delay) - p) * e.tone; o[i * 2] += p * e.left; o[i * 2 + 1] += p * e.right; } tapLow[c] = p; }
            if (now.send > 1e-5f || g.send > 1e-5f) { const f32 d = (g.send - now.send) * k * inv; now.sendTone += (g.sendTone - now.sendTone) * k; at = start; const f32 delay = now.ear[0].delay; for (u32 i = 0; i < m; i++, at++) { now.send += d; sendLow += (read(delay) - sendLow) * now.sendTone; s[b + i] = sendLow * now.send; } } at = start + m;
        }
    }
};
inline void voiceProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Voice*>(n)->process(in[0], out[0], out[1], min(*a, *b)); }
inline ma_node_vtable s_voice{voiceProcess, nullptr, 1, 2, MA_NODE_FLAG_CONTINUOUS_PROCESSING};

// ---- a bus: volume, muffling and a meter ----
struct BusParams { f32 volume = 1, tone = 1, seconds = .05f; };
struct Bus : Node<BusParams> {
    f32 low[2][2] = {}; std::atomic<f32> level{0};
    void process(const f32* x, f32* y, u32 n) { if (fetch()) now = goal; const f32 k = 1 - std::exp(-1 / (kRate * max(goal.seconds, .005f))); f32 peak = 0; for (u32 i = 0; i < n; i++) { now.volume += (goal.volume - now.volume) * k; now.tone += (goal.tone - now.tone) * k; for (int c = 0; c < 2; c++) { f32 &p = low[c][0], &q = low[c][1]; p += (x[i * 2 + c] - p) * now.tone; q += (p - q) * now.tone; y[i * 2 + c] = q * now.volume; peak = max(peak, std::fabs(q)); } } const f32 old = level.load(std::memory_order_relaxed) * std::exp(-f32(n) / (kRate * .15f)); level.store(max(peak, old), std::memory_order_relaxed); }
};
inline void busProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Bus*>(n)->process(in[0], out[0], min(*a, *b)); }
inline ma_node_vtable s_bus{busProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};

// ---- reverb: eight delay lines that feed each other ----
struct ReverbParams { f32 seconds = .5f, level = 0, tone = .5f; };
struct Reverb : Node<ReverbParams> {
    static constexpr u32 kLen[8] = {1553, 1847, 2131, 2467, 2801, 3169, 3547, 4001}, kAll[4] = {149, 211, 307, 421}; vector<f32> line[8], all[4]; u32 at = 0, quiet = 0; f32 low[8] = {}; std::atomic<bool> wipe{false}; Reverb() { for (int i = 0; i < 8; i++) line[i].resize(kLen[i]); for (int i = 0; i < 4; i++) all[i].resize(kAll[i]); }
    void process(const f32* x, f32* y, u32 n) {
        if (fetch()) now = goal; if (wipe.exchange(false)) { for (auto& l : line) std::fill(l.begin(), l.end(), 0.f); for (auto& l : all) std::fill(l.begin(), l.end(), 0.f); memset(low, 0, sizeof low); } f32 loud = 0; for (u32 i = 0; i < n; i++) loud = max(loud, std::fabs(x[i])); quiet = loud > 1e-6f ? 0 : quiet + n; if (quiet > u32(kRate * (goal.seconds * 1.2f + .2f))) { memset(y, 0, n * 8); return; }
        for (u32 b = 0; b < n; b += kBlock) {
            const u32 m = min(kBlock, n - b); const f32 k = 1 - std::exp(-f32(m) / (kRate * .15f)); now.seconds += (goal.seconds - now.seconds) * k; now.tone += (goal.tone - now.tone) * k; const f32 l0 = now.level; now.level += (goal.level - now.level) * k; f32 g[8], sum = 0; for (int i = 0; i < 8; i++) { g[i] = std::pow(10.f, -3 * f32(kLen[i]) / (kRate * max(now.seconds, .05f))); sum += g[i] * g[i]; } const f32 norm = std::sqrt(max(1 - sum / 8, .001f)) * .7f;
            for (u32 i = 0; i < m; i++, at++) {
                f32 v = x[b + i]; for (int a = 0; a < 4; a++) { f32& d = all[a][at % kAll[a]]; const f32 o = d - v * .6f; d = v + o * .6f; v = o; } f32 q[8]; for (int c = 0; c < 8; c++) { const f32 r = line[c][at % kLen[c]]; low[c] += (r - low[c]) * now.tone; q[c] = low[c] * g[c]; }
                f32 L = q[0] - q[1] + q[2] - q[3] + q[4] - q[5] + q[6] - q[7], R = q[0] + q[1] - q[2] - q[3] + q[4] + q[5] - q[6] - q[7]; for (int s = 1; s < 8; s *= 2) for (int c = 0; c < 8; c += s * 2) for (int e = c; e < c + s; e++) { const f32 u = q[e], w = q[e + s]; q[e] = u + w; q[e + s] = u - w; } for (int c = 0; c < 8; c++) line[c][at % kLen[c]] = q[c] * .35355339f + v; const f32 lv = (l0 + (now.level - l0) * f32(i) / f32(m)) * norm * .35f; y[(b + i) * 2] = L * lv; y[(b + i) * 2 + 1] = R * lv; } }
    }
};
inline void reverbProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Reverb*>(n)->process(in[0], out[0], min(*a, *b)); }
inline ma_node_vtable s_reverb{reverbProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};

// ---- limiter at the end: a hundred explosions at once stay clean ----
struct Limiter { ma_node_base base; f32 ahead[256] = {}; u32 at = 0; f32 gain = 1, hold = 1;
    void process(const f32* x, f32* y, u32 n) { for (u32 i = 0; i < n; i++, at++) { const f32 p = max(std::fabs(x[i * 2]), std::fabs(x[i * 2 + 1])), want = p > .96f ? .96f / p : 1; hold = want < hold ? want : hold + (1 - hold) * .00012f; gain += (hold - gain) * (hold < gain ? .06f : .01f); f32* d = &ahead[(at & 127) * 2]; y[i * 2] = clamp(d[0] * gain, -1.f, 1.f); y[i * 2 + 1] = clamp(d[1] * gain, -1.f, 1.f); d[0] = x[i * 2]; d[1] = x[i * 2 + 1]; } } };
inline void limiterProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Limiter*>(n)->process(in[0], out[0], min(*a, *b)); }
inline ma_node_vtable s_limiter{limiterProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};
} // namespace core::dsp
