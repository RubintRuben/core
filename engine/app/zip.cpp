// Core Engine - one .zip file of a folder, for sending a finished game. All cores compress: files are cut into pieces, and each piece knows the 32 KB before it, so that the result is as small as with one core
#include "app/app.h"
#include "base/file.h"
#include <windows.h>
#include <condition_variable>
#include <zlib.h>

namespace core {
namespace {
struct Piece { u32 file = 0; u64 at = 0; u32 size = 0; bool last = false, done = false; vector<u8> packed; uLong crc = 0; };
struct Item { string from, name; u64 size = 0, packed = 0, header = 0; uLong crc = 0; bool big() const { return size >= 0xF0000000ull; } };
struct Bytes { vector<u8> b; void u(u64 v, int n) { for (int i = 0; i < n; i++) b.push_back(u8(v >> (8 * i))); } void s(const string& x) { b.insert(b.end(), x.begin(), x.end()); } };
constexpr u32 kPiece = 1 << 20, kBefore = 32768;

bool compress(z_stream& z, FILE* f, const Item& it, Piece& p, vector<u8>& in) {
    const u32 before = u32(min<u64>(p.at, kBefore)); in.resize(size_t(before) + p.size); if (_fseeki64(f, i64(p.at - before), SEEK_SET) || fread(in.data(), 1, in.size(), f) != in.size()) return false;
    const u8* d = in.data() + before; p.crc = crc32(0, d, p.size); deflateReset(&z); if (before) deflateSetDictionary(&z, in.data(), before);
    p.packed.resize(deflateBound(&z, p.size) + 16); z.next_in = const_cast<u8*>(d); z.avail_in = p.size; z.next_out = p.packed.data(); z.avail_out = uInt(p.packed.size());
    const int r = deflate(&z, p.last ? Z_FINISH : Z_SYNC_FLUSH); if (r != (p.last ? Z_STREAM_END : Z_OK) || z.avail_in) return false; p.packed.resize(p.packed.size() - z.avail_out); return it.size >= p.at + p.size;
}
void fields(Bytes& h, const Item& it, u32 time) { // what the header of a file and the list at the end have in common
    const u32 none = 0xFFFFFFFF; h.u(1 << 11, 2); /* names in UTF-8 */ h.u(8, 2); h.u(time, 4); h.u(it.crc, 4); h.u(it.big() ? none : it.packed, 4); h.u(it.big() ? none : it.size, 4); h.u(it.name.size(), 2);
}
} // namespace

bool writeZip(const string& path, const string& folder, const std::function<bool(f32)>& show, string& error) {
    vector<Item> items; vector<Piece> pieces; u64 all = 0; const string top = fs::fileName(folder) + "/";
    for (auto& e : fs::list(folder, true)) if (!e.directory) { Item it; it.from = e.path; it.name = top + fs::relative(e.path, folder); it.size = e.size; all += e.size; u64 at = 0; do { Piece p; p.file = u32(items.size()); p.at = at; p.size = u32(min<u64>(kPiece, e.size - at)); at += p.size; p.last = at >= e.size; pieces.push_back(std::move(p)); } while (at < e.size); items.push_back(std::move(it)); }
    FILE* out = _wfopen(widen(path).c_str(), L"wb"); if (!out) { error = "cannot write " + path; return false; } SYSTEMTIME now; GetLocalTime(&now); const u32 time = u32((now.wYear - 1980) << 9 | now.wMonth << 5 | now.wDay) << 16 | u32(now.wHour << 11 | now.wMinute << 5 | now.wSecond / 2);

    std::mutex mu; std::condition_variable ready, room; std::atomic<bool> stop{false}; size_t next = 0, written = 0; string bad; const u32 threads = max(std::thread::hardware_concurrency(), 2u) - 1; const size_t ahead = threads * 4; vector<std::thread> workers;
    for (u32 t = 0; t < threads; t++) workers.emplace_back([&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); z_stream z{}; const bool started = deflateInit2(&z, 6, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) == Z_OK; vector<u8> in; FILE* f = nullptr; u32 open = ~0u;
        for (;;) {
            size_t k; { std::unique_lock l(mu); room.wait(l, [&] { return stop || next >= pieces.size() || next < written + ahead; }); if (stop || next >= pieces.size()) break; k = next++; } Piece& p = pieces[k]; const Item& it = items[p.file];
            if (open != p.file) { if (f) fclose(f); f = _wfopen(widen(it.from).c_str(), L"rb"); open = p.file; } const bool good = started && f && compress(z, f, it, p, in); { std::lock_guard l(mu); p.done = true; if (!good && bad.empty()) bad = "cannot read " + it.from; } ready.notify_one();
        }
        if (f) fclose(f); if (started) deflateEnd(&z);
    });

    u64 at = 0, seen = 0; bool good = true, going = true; auto put = [&](const void* d, size_t n) { if (n && fwrite(d, 1, n, out) != n) good = false; at += n; };
    for (size_t k = 0; k < pieces.size() && good && going; k++) {
        Piece& p = pieces[k]; Item& it = items[p.file]; if (!p.at) { it.header = at; Bytes h; h.u(0x04034B50, 4); h.u(it.big() ? 45 : 20, 2); fields(h, it, time); h.u(it.big() ? 20 : 0, 2); h.s(it.name); if (it.big()) { h.u(1, 2); h.u(16, 2); h.u(0, 8); h.u(0, 8); } put(h.b.data(), h.b.size()); it.crc = crc32(0, nullptr, 0); }
        for (;;) { { std::unique_lock l(mu); if (ready.wait_for(l, std::chrono::milliseconds(15), [&] { return p.done; })) break; } if (!(going = show(f32(f64(seen) / f64(max<u64>(all, 1)))))) break; } if (!going) break; { std::lock_guard l(mu); if (!bad.empty()) break; }
        put(p.packed.data(), p.packed.size()); it.packed += p.packed.size(); it.crc = crc32_combine(it.crc, p.crc, z_off_t(p.size)); seen += p.size; p.packed = {}; { std::lock_guard l(mu); written = k + 1; } room.notify_all(); if (!(k & 7)) going = show(f32(f64(seen) / f64(max<u64>(all, 1))));
        if (p.last) { /* now the sizes are known */ Bytes h; h.u(it.crc, 4); h.u(it.big() ? 0xFFFFFFFF : it.packed, 4); h.u(it.big() ? 0xFFFFFFFF : it.size, 4); bool ok = !_fseeki64(out, i64(it.header + 14), SEEK_SET) && fwrite(h.b.data(), 1, 12, out) == 12; if (it.big()) { Bytes x; x.u(it.size, 8); x.u(it.packed, 8); ok &= !_fseeki64(out, i64(it.header + 30 + it.name.size() + 4), SEEK_SET) && fwrite(x.b.data(), 1, 16, out) == 16; } if (!ok || _fseeki64(out, i64(at), SEEK_SET)) good = false; }
    }
    { std::lock_guard l(mu); stop = true; } room.notify_all(); for (auto& t : workers) t.join();

    if (good && going && bad.empty()) { // the list of all files
        const u64 begin = at; Bytes c; for (auto& it : items) { Bytes x; if (it.big()) { x.u(it.size, 8); x.u(it.packed, 8); } const bool far_ = it.header >= 0xFFFFFFFF; if (far_) x.u(it.header, 8); c.u(0x02014B50, 4); c.u(45, 2); c.u(it.big() || far_ ? 45 : 20, 2); fields(c, it, time); c.u(x.b.empty() ? 0 : x.b.size() + 4, 2); c.u(0, 2); c.u(0, 2); c.u(0, 2); c.u(0, 4); c.u(far_ ? 0xFFFFFFFF : it.header, 4); c.s(it.name); if (!x.b.empty()) { c.u(1, 2); c.u(x.b.size(), 2); c.b.insert(c.b.end(), x.b.begin(), x.b.end()); } }
        const u64 bytes = c.b.size(), n = items.size(); const bool big = begin + bytes >= 0xFFFFFFFF || n >= 0xFFFF; if (big) { c.u(0x06064B50, 4); c.u(44, 8); c.u(45, 2); c.u(45, 2); c.u(0, 4); c.u(0, 4); c.u(n, 8); c.u(n, 8); c.u(bytes, 8); c.u(begin, 8); c.u(0x07064B50, 4); c.u(0, 4); c.u(begin + bytes, 8); c.u(1, 4); }
        c.u(0x06054B50, 4); c.u(0, 4); c.u(min<u64>(n, 0xFFFF), 2); c.u(min<u64>(n, 0xFFFF), 2); c.u(big ? 0xFFFFFFFF : bytes, 4); c.u(big ? 0xFFFFFFFF : begin, 4); c.u(0, 2); put(c.b.data(), c.b.size());
    }
    if (fclose(out)) good = false; if (good && going && bad.empty()) return true; DeleteFileW(widen(path).c_str()); error = !going ? "cancelled" : !bad.empty() ? bad : "cannot write " + path; return false;
}
} // namespace core
