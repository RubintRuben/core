// Core Engine - the signal processing of the mixer: one node per voice, one per bus and a limiter. Runs on the audio thread.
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

// ---- a voice: every ear hears the sound with its own delay, level and tone; plus echoes from walls and a feed for the room, see echo.h ----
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
            if (g.flat) { f32 v = now.volume; const f32 d = (g.volume - v) * k * inv; const f32 e = (g.send - now.send) * k * inv; for (u32 i = 0; i < m; i++) { v += d; now.send += e; o[i * 2] = in[i * 2] * v; o[i * 2 + 1] = in[i * 2 + 1] * v; s[b + i] = (in[i * 2] + in[i * 2 + 1]) * .5f * now.send; } now.volume = v; continue; }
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

// ---- the small microphone of a camera: no deep bass, dull treble, a level that it sets by itself. A bang drives it into its limit, then everything else is quiet for a moment ----
struct Microphone { std::atomic<f32> amount{0}; f32 m = 0, heard = 0, gain = 1, deep[2] = {}, low[2][2] = {};
    void process(f32* x, u32 n) { const f32 want = amount.load(std::memory_order_relaxed); if (want <= 0 && m < 1e-3f) { m = 0; return; } const f32 kd = pole(95), kl = pole(9500), up = 1 - std::exp(-1 / (kRate * .004f)), down = 1 - std::exp(-1 / (kRate * .55f));
        for (u32 i = 0; i < n; i++) { m += (want - m) * .0002f; f32 y[2]; for (int c = 0; c < 2; c++) { const f32 v = x[i * 2 + c]; deep[c] += (v - deep[c]) * kd; f32 &p = low[c][0], &q = low[c][1]; p += (v - deep[c] * .8f - p) * kl; q += (p - q) * kl; y[c] = q; }
            const f32 loud = max(std::fabs(y[0]), std::fabs(y[1])); heard += (loud - heard) * (loud > heard ? up : down); gain = clamp(std::sqrt(.16f / max(heard, .01f)), .32f, 1.9f); for (int c = 0; c < 2; c++) { const f32 v = y[c] * gain * 1.35f; f32& o = x[i * 2 + c]; o += (std::tanh(v) * .92f - o) * m; } } } };
// ---- limiter at the end: a hundred explosions at once stay clean ----
struct Limiter { ma_node_base base; Microphone mic; vector<f32> heard; f32 ahead[256] = {}; u32 at = 0; f32 gain = 1, hold = 1;
    void process(const f32* x, f32* y, u32 n) { if (mic.amount.load(std::memory_order_relaxed) > 0 || mic.m > 0) { heard.assign(x, x + n * 2); mic.process(heard.data(), n); x = heard.data(); } for (u32 i = 0; i < n; i++, at++) { const f32 p = max(std::fabs(x[i * 2]), std::fabs(x[i * 2 + 1])), want = p > .96f ? .96f / p : 1; hold = want < hold ? want : hold + (1 - hold) * .00012f; gain += (hold - gain) * (hold < gain ? .06f : .01f); f32* d = &ahead[(at & 127) * 2]; y[i * 2] = clamp(d[0] * gain, -1.f, 1.f); y[i * 2 + 1] = clamp(d[1] * gain, -1.f, 1.f); d[0] = x[i * 2]; d[1] = x[i * 2 + 1]; } } };
inline void limiterProcess(ma_node* n, const float** in, ma_uint32* a, float** out, ma_uint32* b) { static_cast<Limiter*>(n)->process(in[0], out[0], min(*a, *b)); }
inline ma_node_vtable s_limiter{limiterProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};
} // namespace core::dsp
