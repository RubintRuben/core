#include "assets/video.h"
#include "audio/audio.h"
#include "base/file.h"
#include "base/jobs.h"
#include <condition_variable>
#include <deque>
#include <thread>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "propsys.lib")

namespace core::video {
namespace {
struct Picture { vector<u8> px; f64 t = 0; };
struct Clip {
    string path, wav; u32 w = 0, h = 0; f64 length = 0, clock = 0; rhi::Texture* tex = nullptr; std::thread worker; std::mutex mu; std::condition_variable cv; std::deque<Picture> queue; vector<Picture> spare; Picture now; bool fresh = false, wanted = false /* play() was called */, waiting = false, loop = true, quit = false, restart = false, ended = false, done = false, sound = false; f32 volume = 1; std::atomic<int> soundReady{0}; // 1 ready, -1 silent
};
using Microsoft::WRL::ComPtr; std::mutex s_mu; hash_map<string, std::unique_ptr<Clip>> s_clips; bool s_started = false; int s_available = -1;
bool startup() { if (s_available < 0) { s_available = LoadLibraryW(L"mfplat.dll") && LoadLibraryW(L"mfreadwrite.dll"); if (s_available) s_available = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE)); s_started = s_available == 1; } return s_available == 1; } // editions of Windows without the media features
ComPtr<IMFSourceReader> reader(const string& path, bool picture) {
    ComPtr<IMFAttributes> a; ComPtr<IMFSourceReader> r; MFCreateAttributes(&a, 1); if (picture) a->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE); if (FAILED(MFCreateSourceReaderFromURL(widen(assets::sourcePath(path)).c_str(), a.Get(), &r))) return {}; const DWORD s = picture ? DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM) : DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM); r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE); if (FAILED(r->SetStreamSelection(s, TRUE))) return {};
    ComPtr<IMFMediaType> t; MFCreateMediaType(&t); t->SetGUID(MF_MT_MAJOR_TYPE, picture ? MFMediaType_Video : MFMediaType_Audio); t->SetGUID(MF_MT_SUBTYPE, picture ? MFVideoFormat_RGB32 : MFAudioFormat_PCM); if (!picture) { t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000); t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4); t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 192000); } if (FAILED(r->SetCurrentMediaType(s, nullptr, t.Get()))) return {}; return r;
}
// The next picture; 0 = none any more, -1 = nothing in this sample
int next(IMFSourceReader* r, u32 w, u32 h, Picture& out) {
    DWORD flags = 0; LONGLONG t = 0; ComPtr<IMFSample> s; if (FAILED(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &t, &s)) || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))) return 0; if (!s) return -1; ComPtr<IMFMediaBuffer> b; if (FAILED(s->ConvertToContiguousBuffer(&b))) return -1; out.px.resize(size_t(w) * h * 4); out.t = f64(t) * 1e-7;
    ComPtr<IMF2DBuffer> two; BYTE* p = nullptr; LONG pitch = 0; const bool flat = FAILED(b.As(&two)) || FAILED(two->Lock2D(&p, &pitch)); DWORD n = 0; if (flat) { if (FAILED(b->Lock(&p, nullptr, &n))) return -1; ComPtr<IMFMediaType> ty; UINT32 st = 0; r->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &ty); pitch = ty && SUCCEEDED(ty->GetUINT32(MF_MT_DEFAULT_STRIDE, &st)) ? LONG(st) : LONG(w * 4); if (pitch < 0) p += size_t(-pitch) * (h - 1); if (size_t(std::abs(pitch)) * h > n) { b->Unlock(); return -1; } }
    for (u32 y = 0; y < h; y++) { const u32* q = reinterpret_cast<const u32*>(p + ptrdiff_t(pitch) * y); u32* d = reinterpret_cast<u32*>(out.px.data() + size_t(y) * w * 4); for (u32 x = 0; x < w; x++) d[x] = q[x] | 0xFF000000u; } if (flat) b->Unlock(); else two->Unlock2D(); return 1;
}
void work(Clip* c) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); { auto r = reader(c->path, true); f64 base = 0; Picture p; while (r) {
        bool again = false; { std::unique_lock l(c->mu); c->cv.wait(l, [&] { return c->quit || c->restart || (c->queue.size() < 4 && !c->ended); }); if (c->quit) break; if (c->restart) { c->restart = false; c->ended = false; for (auto& q : c->queue) c->spare.push_back(std::move(q)); c->queue.clear(); base = 0; again = true; } if (!c->spare.empty()) { p = std::move(c->spare.back()); c->spare.pop_back(); } }
        if (again) { PROPVARIANT v; InitPropVariantFromInt64(0, &v); r->SetCurrentPosition(GUID_NULL, v); PropVariantClear(&v); } const int k = next(r.Get(), c->w, c->h, p); if (k < 0) continue; if (!k) { std::unique_lock l(c->mu); if (c->restart) continue; if (!c->loop) { c->ended = true; continue; } l.unlock(); base += c->length; PROPVARIANT v; InitPropVariantFromInt64(0, &v); const bool ok = SUCCEEDED(r->SetCurrentPosition(GUID_NULL, v)); PropVariantClear(&v); if (!ok) break; continue; }
        p.t += base; std::lock_guard l(c->mu); if (!c->restart) c->queue.push_back(std::move(p)); p = {}; } } CoUninitialize();
}
void readSound(Clip* c) { // once, into a file next to the other cooked ones; the audio engine reads it like any sound
    const string src = assets::sourcePath(c->path), dir = assets::config().packaged ? fs::localAppData() + "/video" : assets::config().cacheDir, wav = dir + format("/video_%016llx.wav", hashCombine(hashString(src), fs::modifiedTime(src))); if (fs::exists(wav)) { c->wav = wav; c->soundReady = fs::fileSize(wav) > 44 ? 1 : -1; return; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); vector<u8> d(44); if (auto r = reader(c->path, false)) for (;;) { DWORD flags = 0; ComPtr<IMFSample> s; if (FAILED(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags, nullptr, &s)) || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))) break; if (!s) continue; ComPtr<IMFMediaBuffer> b; BYTE* p; DWORD n; if (SUCCEEDED(s->ConvertToContiguousBuffer(&b)) && SUCCEEDED(b->Lock(&p, nullptr, &n))) { d.insert(d.end(), p, p + n); b->Unlock(); } } CoUninitialize();
    const u32 n = u32(d.size() - 44), head[11] = {0x46464952, n + 36, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, 48000, 192000, 4 | 16 << 16, 0x61746164, n}; memcpy(d.data(), head, 44); fs::createDirectories(dir); if (fs::writeFile(wav, d.data(), d.size()) && n) { c->wav = wav; c->soundReady = 1; } else c->soundReady = -1;
}
Clip* of(string_view p) { auto it = s_clips.find(string(p)); return it == s_clips.end() ? nullptr : it->second.get(); }
}
bool isVideo(string_view p) { const string e = fs::extension(p); return e == ".mp4" || e == ".wmv" || e == ".mov" || e == ".avi" || e == ".m4v"; }
bool open(const string& path, rhi::Texture& tex, u64& ticket, string& error) {
    std::lock_guard g(s_mu); if (!startup()) { error = "this Windows has no media features, videos cannot be shown"; return false; } CoInitializeEx(nullptr, COINIT_MULTITHREADED); Clip* old = of(path); auto r = reader(path, true); if (!r) { error = "cannot open the video " + path; return false; }
    ComPtr<IMFMediaType> t; UINT32 w = 0, h = 0; r->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &t); MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h); if (!w || !h) { error = "no picture in " + path; return false; } if (old) { { std::lock_guard l(old->mu); old->quit = true; } old->cv.notify_all(); if (old->worker.joinable()) old->worker.join(); s_clips.erase(path); }
    auto c = std::make_unique<Clip>(); c->path = path; c->w = w; c->h = h; PROPVARIANT v; PropVariantInit(&v); if (SUCCEEDED(r->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &v))) c->length = f64(v.uhVal.QuadPart) * 1e-7; PropVariantClear(&v); Picture p; int k; while ((k = next(r.Get(), w, h, p)) < 0) {} if (!k) { error = "cannot decode " + path; return false; }
    tex = rhi::createTexture({.width = w, .height = h, .format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, .name = "video"}); const rhi::MipData m{p.px.data(), w * 4, h}; ticket = rhi::uploadTextureAsync(tex, {&m, 1}); rhi::flushUploads(); Clip* q = c.get(); s_clips[path] = std::move(c); q->worker = std::thread(work, q); return true;
}
void play(string_view p, bool loop, f32 volume) { TextureAsset* a = assets::texture(p, TextureUsage::Color); std::lock_guard g(s_mu); Clip* c = of(p); if (!c) { // still opening
        if (a->state == AssetState::Failed) return; auto w = string(p); jobs::background([w, loop, volume] { for (int i = 0; i < 5000; i++) { { std::lock_guard l(s_mu); if (Clip* c = of(w)) { c->wanted = c->waiting = true; c->loop = loop; c->volume = volume; readSound(c); return; } } std::this_thread::sleep_for(std::chrono::milliseconds(2)); } }); return; }
    c->wanted = c->waiting = true; c->done = false; c->loop = loop; c->volume = volume; if (!c->soundReady) jobs::background([c] { readSound(c); }); }
void stop(string_view p) { std::lock_guard g(s_mu); if (Clip* c = of(p)) { c->wanted = c->waiting = false; c->done = true; if (c->sound) audio().stopSound(c->wav); c->sound = false; } }
bool playing(string_view p) { std::lock_guard g(s_mu); Clip* c = of(p); return c ? c->wanted && !c->done : assets::texture(p, TextureUsage::Color)->state == AssetState::Loading; }
f32 time(string_view p) { std::lock_guard g(s_mu); Clip* c = of(p); return c ? f32(c->length > 0 ? std::fmod(c->clock, c->length) : c->clock) : 0; } f32 length(string_view p) { std::lock_guard g(s_mu); Clip* c = of(p); return c ? f32(c->length) : 0; } float2 size(string_view p) { std::lock_guard g(s_mu); Clip* c = of(p); return c ? float2(f32(c->w), f32(c->h)) : float2(); }
void update(f32 dt) {
    std::unique_lock g(s_mu, std::try_to_lock); if (!g) return; for (auto& [k, c] : s_clips) {
        if (c->waiting) { if (!c->soundReady) continue; { std::lock_guard l(c->mu); c->restart = true; } c->cv.notify_all(); c->waiting = false; c->clock = 0; c->done = false; if (c->soundReady > 0) { audio().play(c->wav, c->volume, 1, "voice"); c->sound = true; } continue; } if (c->done) continue; std::lock_guard l(c->mu); if (c->restart) continue; if (!(c->clock == 0 && c->queue.empty())) c->clock += dt;
        while (!c->queue.empty() && c->queue.front().t <= c->clock) { if (!c->now.px.empty()) c->spare.push_back(std::move(c->now)); c->now = std::move(c->queue.front()); c->queue.pop_front(); c->fresh = true; } if (c->ended && c->queue.empty() && c->clock >= c->length) { c->done = true; c->sound = false; } c->cv.notify_all(); }
}
void upload(rhi::Cmd& b) {
    std::unique_lock g(s_mu, std::try_to_lock); if (!g) return; for (auto& [k, c] : s_clips) { if (!c->fresh) continue; TextureAsset* a = assets::texture(k, TextureUsage::Color); if (a->state != AssetState::Ready || a->tex.width != c->w) continue; c->fresh = false; const u32 pitch = (c->w * 4 + 255) & ~255u; rhi::UploadSlice s = rhi::allocUpload(u64(pitch) * c->h, 512); for (u32 y = 0; y < c->h; y++) memcpy(static_cast<u8*>(s.cpu) + size_t(y) * pitch, c->now.px.data() + size_t(y) * c->w * 4, size_t(c->w) * 4);
        b.transition(a->tex, D3D12_RESOURCE_STATE_COPY_DEST); b.flush(); D3D12_TEXTURE_COPY_LOCATION d{a->tex.res.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, q{s.res, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; q.PlacedFootprint = {s.offset, {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, c->w, c->h, 1, pitch}}; b.list->CopyTextureRegion(&d, 0, 0, 0, &q, nullptr); b.transition(a->tex, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); b.flush(); }
}
void shutdown() { std::lock_guard g(s_mu); for (auto& [k, c] : s_clips) { { std::lock_guard l(c->mu); c->quit = true; } c->cv.notify_all(); if (c->worker.joinable()) c->worker.join(); } s_clips.clear(); }
} // namespace core::video
