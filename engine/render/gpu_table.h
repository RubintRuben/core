// Core Engine - CPU mirrored GPU tables. Edit on the CPU, sync() uploads only what changed.
#pragma once
#include "rhi/rhi.h"

namespace core {
class RangeAllocator { // first fit, coalescing free list
public:
    static constexpr u64 kNone = ~0ull;
    u64 alloc(u64 size, u64 align = 1) {
        for (size_t i = 0; i < m_free.size(); i++) {
            Range r = m_free[i]; u64 at = alignUp(r.at, align), pad = at - r.at; if (r.size < size + pad) continue;
            m_free.erase(m_free.begin() + i); if (r.size > size + pad) m_free.insert(m_free.begin() + i, {at + size, r.size - size - pad}); if (pad) m_free.insert(m_free.begin() + i, {r.at, pad}); return at;
        }
        return kNone;
    }
    void release(u64 at, u64 size) {
        if (!size) return; auto it = std::lower_bound(m_free.begin(), m_free.end(), at, [](const Range& r, u64 v) { return r.at < v; }); size_t i = size_t(it - m_free.begin()); m_free.insert(it, {at, size});
        if (i + 1 < m_free.size() && m_free[i].at + m_free[i].size == m_free[i + 1].at) { m_free[i].size += m_free[i + 1].size; m_free.erase(m_free.begin() + i + 1); }
        if (i > 0 && m_free[i - 1].at + m_free[i - 1].size == m_free[i].at) { m_free[i - 1].size += m_free[i].size; m_free.erase(m_free.begin() + i); }
    }
private:
    struct Range { u64 at, size; }; vector<Range> m_free;
};

template <class T> class GpuTable : NoCopy {
public:
    explicit GpuTable(const char* name) : m_name(name) {}
    u32 alloc(u32 n) {
        u64 a = m_ranges.alloc(n); if (a == RangeAllocator::kNone) { u32 old = u32(m_cpu.size()), cap = max(max(256u, old * 2), old + n); m_cpu.resize(cap); m_ranges.release(old, cap - old); a = m_ranges.alloc(n); } mark(u32(a), n); return u32(a);
    }
    void free(u32 at, u32 n) { m_ranges.release(at, n); }
    void resizeDense(u32 n) { if (n > m_cpu.size()) m_cpu.resize(max<size_t>(n, m_cpu.size() * 2)); } // for tables managed as a plain array instead of alloc()
    const T& operator[](u32 i) const { return m_cpu[i]; }
    T* data() { return m_cpu.data(); }
    T& edit(u32 i) { mark(i, 1); return m_cpu[i]; }
    void mark(u32 at, u32 n) { if (!m_dirty.empty() && m_dirty.back().first + m_dirty.back().second == at) m_dirty.back().second += n; else m_dirty.push_back({at, n}); }
    bool empty() const { return m_cpu.empty(); }
    bool dirty() const { return !m_dirty.empty(); }
    u32 srv() const { return m_buf.srv; }
    void sync(rhi::Cmd& c, u32 used = ~0u) {
        const u32 count = min(u32(m_cpu.size()), used); if (!m_buf || m_buf.size < max<u64>(m_cpu.size(), 1) * sizeof(T)) { rhi::destroy(m_buf); m_buf = rhi::createBuffer({.size = max<u64>(m_cpu.size(), 64) * sizeof(T), .stride = sizeof(T), .name = m_name}); m_dirty.assign(1, {0, u32(m_cpu.size())}); }
        vector<std::pair<u32, u32>> later; // what lies behind the used part now is written as soon as that grows again. Forgotten, the card would find things there that were thrown away long ago
        if (!m_dirty.empty()) {
            std::sort(m_dirty.begin(), m_dirty.end()); vector<std::pair<u32, u32>> r; u64 total = 0; const u32 gap = max(1u, 512u / u32(sizeof(T)));
            for (auto [a, n] : m_dirty) { if (a + n > count) { const u32 b = max(a, count); if (!later.empty() && b <= later.back().first + later.back().second) later.back().second = max(later.back().second, a + n - later.back().first); else later.push_back({b, a + n - b}); } if (a >= count) continue; u32 e = min(a + n, count); if (!r.empty() && a <= r.back().second + gap) r.back().second = max(r.back().second, e); else r.push_back({a, e}); }
            if (r.size() > 4096) r.assign(1, {r.front().first, r.back().second}); for (auto [a, e] : r) total += e - a;
            if (total) { rhi::UploadSlice s = rhi::allocUpload(total * sizeof(T), 16); c.transition(m_buf, D3D12_RESOURCE_STATE_COPY_DEST); c.flush(); u64 o = 0; for (auto [a, e] : r) { u64 n = u64(e - a) * sizeof(T); memcpy(static_cast<u8*>(s.cpu) + o, &m_cpu[a], n); c.list->CopyBufferRegion(m_buf.res.Get(), u64(a) * sizeof(T), s.res, s.offset + o, n); o += n; } }
        }
        m_dirty.swap(later); c.transition(m_buf, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    }
    void shutdown() { rhi::destroy(m_buf); m_cpu.clear(); m_dirty.clear(); m_ranges = {}; }
private:
    const char* m_name; vector<T> m_cpu; RangeAllocator m_ranges; rhi::Buffer m_buf; vector<std::pair<u32, u32>> m_dirty;
};
} // namespace core
