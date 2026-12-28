#include "rhi/rhi_internal.h"

namespace core::rhi {
void Cmd::transition(Texture& t, D3D12_RESOURCE_STATES s, u32 mip) {
    auto push = [&](D3D12_RESOURCE_STATES from, u32 sub) {
        if (from == s) { if (s == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) uav(t.res.Get()); return; }
        D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition = {t.res.Get(), sub, from, s}; m_barriers.push_back(b); };
    if (mip == ~0u) {
        if (t.state.size() == 1) push(t.state[0], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);
        else for (u32 m = 0; m < t.mips; m++) push(t.state[m], m);
        t.state.assign(1, s); return;
    }
    if (t.state.size() == 1 && t.mips > 1) t.state.assign(t.mips, t.state[0]);
    push(t.state[t.mips > 1 ? mip : 0], t.mips > 1 ? mip : D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES); t.state[t.mips > 1 ? mip : 0] = s;
}
void Cmd::transition(Buffer& b, D3D12_RESOURCE_STATES s) {
    if (b.state == s) { if (s == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) uav(b.res.Get()); return; }
    D3D12_RESOURCE_BARRIER r{}; r.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; r.Transition = {b.res.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, b.state, s}; m_barriers.push_back(r); b.state = s;
}
void Cmd::uav(ID3D12Resource* r) { D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b.UAV.pResource = r; m_barriers.push_back(b); }
void Cmd::flush() { if (!m_barriers.empty()) { list->ResourceBarrier(u32(m_barriers.size()), m_barriers.data()); m_barriers.clear(); } }

void Cmd::bindGlobals(D3D12_GPU_VIRTUAL_ADDRESS fc) {
    ID3D12DescriptorHeap* h = g.views.heap.Get(); list->SetDescriptorHeaps(1, &h);
    list->SetComputeRootSignature(g.root.Get()); list->SetGraphicsRootSignature(g.root.Get());
    if (fc) { list->SetComputeRootConstantBufferView(1, fc); list->SetGraphicsRootConstantBufferView(1, fc); }
}
void Cmd::dispatch(Pipeline* p, const void* push, u32 n, u32 x, u32 y, u32 z) {
    if (!x || !y || !z) return; flush(); list->SetPipelineState(pso(p)); if (n) list->SetComputeRoot32BitConstants(0, n / 4, push, 0); list->Dispatch(x, y, z);
}
void Cmd::computeIndirect(Pipeline* p, const void* push, u32 n, Buffer& args, u64 off) {
    if (!(args.state & D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)) transition(args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT); flush(); list->SetPipelineState(pso(p)); if (n) list->SetComputeRoot32BitConstants(0, n / 4, push, 0);
    list->ExecuteIndirect(g.sigDispatch.Get(), 1, args.res.Get(), off, nullptr, 0);
}
void Cmd::beginRender(std::initializer_list<Texture*> colors, Texture* depth, bool clearDepth, const f32* clearColor) {
    D3D12_CPU_DESCRIPTOR_HANDLE rt[8]; u32 n = 0; Texture* any = depth;
    for (Texture* t : colors) { transition(*t, D3D12_RESOURCE_STATE_RENDER_TARGET); rt[n++] = rtvHandle(t->rtv); any = t; }
    D3D12_CPU_DESCRIPTOR_HANDLE ds{}; if (depth) { transition(*depth, D3D12_RESOURCE_STATE_DEPTH_WRITE); ds = dsvHandle(depth->dsv); }
    flush(); list->OMSetRenderTargets(n, rt, FALSE, depth ? &ds : nullptr);
    if (clearColor) for (u32 i = 0; i < n; i++) list->ClearRenderTargetView(rt[i], clearColor, 0, nullptr);
    if (depth && clearDepth) list->ClearDepthStencilView(ds, D3D12_CLEAR_FLAG_DEPTH, 0, 0, 0, nullptr);
    if (any) viewport(any->width, any->height);
}
void Cmd::viewport(u32 w, u32 h) { D3D12_VIEWPORT v{0, 0, f32(w), f32(h), 0, 1}; D3D12_RECT r{0, 0, LONG(w), LONG(h)}; list->RSSetViewports(1, &v); list->RSSetScissorRects(1, &r); }
void Cmd::graphics(Pipeline* p, const void* push, u32 n) { flush(); list->SetPipelineState(pso(p)); if (n) list->SetGraphicsRoot32BitConstants(0, n / 4, push, 0); }
void Cmd::clearDepth(Texture& t, const D3D12_RECT* parts, u32 count) { transition(t, D3D12_RESOURCE_STATE_DEPTH_WRITE); flush(); list->ClearDepthStencilView(dsvHandle(t.dsv), D3D12_CLEAR_FLAG_DEPTH, 0, 0, count, parts); }
ID3D12CommandSignature* meshSignature() { return g.sigMesh.Get(); }
void Cmd::meshIndirect(Buffer& args, u64 off) { transition(args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT); flush(); list->ExecuteIndirect(g.sigMesh.Get(), 1, args.res.Get(), off, nullptr, 0); }
void Cmd::copyBuffer(Buffer& dst, u64 dO, const Buffer& src, u64 sO, u64 size) { transition(dst, D3D12_RESOURCE_STATE_COPY_DEST); flush(); list->CopyBufferRegion(dst.res.Get(), dO, src.res.Get(), sO, size); }
void Cmd::upload(Buffer& dst, u64 off, const void* data, u64 size) {
    if (!size) return;
    UploadSlice s = allocUpload(size, 16); memcpy(s.cpu, data, size);
    transition(dst, D3D12_RESOURCE_STATE_COPY_DEST); flush(); list->CopyBufferRegion(dst.res.Get(), off, s.res, s.offset, size);
}
void Cmd::clear(Texture& t, f32 r, f32 gg, f32 b, f32 a) {
    transition(t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); flush(); f32 v[4] = {r, gg, b, a};
    for (u32 u : t.uav) list->ClearUnorderedAccessViewFloat(g.views.gpu(u), g.clearViews.cpu(u), t.res.Get(), v, 0, nullptr);
    uav(t.res.Get());
}
void Cmd::clear(Buffer& b, u32 value) {
    // The shader visible view has to be raw as well: use a temporary descriptor when the buffer is structured
    transition(b, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); flush(); u32 v[4] = {value, value, value, value};
    D3D12_UNORDERED_ACCESS_VIEW_DESC u{}; u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; u.Format = DXGI_FORMAT_R32_TYPELESS; u.Buffer.NumElements = u32(b.size / 4); u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    u32 tmp = allocDescriptor(); g.device->CreateUnorderedAccessView(b.res.Get(), nullptr, &u, g.views.cpu(tmp));
    list->ClearUnorderedAccessViewUint(g.views.gpu(tmp), g.clearViews.cpu(b.uav), b.res.Get(), v, 0, nullptr); freeDescriptor(tmp);
    uav(b.res.Get());
}
void Cmd::beginTimer(const char* name) {
    if (g.desc.debugLayer) { flush(); std::wstring w = widen(name); list->BeginEvent(0, w.c_str(), UINT((w.size() + 1) * 2)); } // names passes in DRED output and captures
    Frame& f = g.frames[frameSlot()]; if (f.queryCount + 2 > 510) { g.timerStack.push_back(~0u); return; }
    flush(); f.timers.push_back({name, f.queryCount, f.queryCount + 1, u32(g.timerStack.size())}); list->EndQuery(f.queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, f.queryCount); f.queryCount += 2; g.timerStack.push_back(u32(f.timers.size() - 1));
}
void Cmd::endTimer() { if (g.desc.debugLayer) list->EndEvent(); if (g.timerStack.empty()) return; u32 i = g.timerStack.back(); g.timerStack.pop_back(); if (i == ~0u) return; Frame& f = g.frames[frameSlot()]; flush(); list->EndQuery(f.queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, f.timers[i].end); }

// ---- async uploads on the copy queue ------------------------------------------------------------------------------
namespace {
struct Batch { ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12GraphicsCommandList> list; vector<Buffer> staging; u64 used = 0; u64 fence = 0; bool open = false; };
struct Uploader { std::mutex mutex; ComPtr<ID3D12Fence> fence; u64 value = 0; Batch batches[4]; u32 cur = 0; HANDLE event = nullptr; } u;
constexpr u64 kStaging = 64ull << 20;
}
void initUploader() {
    D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_COPY, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    check(g.device->CreateCommandQueue(&qd, IID_PPV_ARGS(&g.copyQueue)), "copy queue"); check(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&u.fence)), "copy fence"); u.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    for (Batch& b : u.batches) {
        check(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&b.alloc)), "copy allocator");
        check(g.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, b.alloc.Get(), nullptr, IID_PPV_ARGS(&b.list)), "copy list"); b.list->Close();
    }
}
static void waitCopy(u64 v) { if (u.fence->GetCompletedValue() < v) { HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr); u.fence->SetEventOnCompletion(v, e); WaitForSingleObject(e, INFINITE); CloseHandle(e); } }
static u64 submitLocked() {
    Batch& b = u.batches[u.cur]; if (!b.open) return u.value;
    b.list->Close(); ID3D12CommandList* l = b.list.Get(); g.copyQueue->ExecuteCommandLists(1, &l); g.copyQueue->Signal(u.fence.Get(), ++u.value);
    b.fence = u.value; b.open = false; u.cur = (u.cur + 1) % 4; return u.value;
}
static Batch& openLocked(u64 need) {
    if (Batch& c = u.batches[u.cur]; c.open && c.used + need > kStaging) submitLocked();
    Batch& b = u.batches[u.cur];
    if (!b.open) { waitCopy(b.fence); b.staging.resize(std::min<size_t>(b.staging.size(), 1)); b.used = 0; b.alloc->Reset(); b.list->Reset(b.alloc.Get(), nullptr); b.open = true; }
    if (b.staging.empty()) b.staging.push_back(createBuffer({.size = kStaging, .memory = Memory::Upload, .noViews = true, .name = "copy staging"}));
    return b;
}
static std::pair<ID3D12Resource*, u64> stage(Batch& b, u64 size, u8*& cpu) {
    if (size > kStaging) { b.staging.push_back(createBuffer({.size = size, .memory = Memory::Upload, .noViews = true, .name = "copy staging (large)"})); cpu = b.staging.back().mapped; b.used = kStaging; return {b.staging.back().res.Get(), 0}; }
    u64 at = alignUp<u64>(b.used, 512); b.used = at + size; cpu = b.staging[0].mapped + at; return {b.staging[0].res.Get(), at};
}
u64 uploadBufferAsync(Buffer& dst, u64 off, const void* data, u64 size) {
    std::lock_guard l(u.mutex); Batch& b = openLocked(size + 512); u8* cpu; auto [res, at] = stage(b, size, cpu);
    memcpy(cpu, data, size); b.list->CopyBufferRegion(dst.res.Get(), off, res, at, size); return u.value + 1;
}
u64 uploadTextureAsync(Texture& t, span<const MipData> mips) {
    D3D12_RESOURCE_DESC rd = t.res->GetDesc(); vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(mips.size()); u64 total;
    g.device->GetCopyableFootprints(&rd, 0, u32(mips.size()), 0, fp.data(), nullptr, nullptr, &total);
    std::lock_guard l(u.mutex); Batch& b = openLocked(total + 512); u8* cpu; auto [res, at] = stage(b, total, cpu);
    for (u32 m = 0; m < mips.size(); m++) {
        u8* d = cpu + fp[m].Offset; const u8* s = static_cast<const u8*>(mips[m].data);
        for (u32 y = 0; y < mips[m].rows; y++) memcpy(d + u64(y) * fp[m].Footprint.RowPitch, s + u64(y) * mips[m].rowPitch, mips[m].rowPitch);
        D3D12_TEXTURE_COPY_LOCATION dl{t.res.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, sl{res, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; dl.SubresourceIndex = m; sl.PlacedFootprint = fp[m]; sl.PlacedFootprint.Offset += at;
        b.list->CopyTextureRegion(&dl, 0, 0, 0, &sl, nullptr);
    }
    return u.value + 1;
}
u64 flushUploads() { std::lock_guard l(u.mutex); return submitLocked(); }
bool uploadDone(u64 t) { return u.fence->GetCompletedValue() >= t; }
void waitUpload(u64 t) { { std::lock_guard l(u.mutex); if (u.value < t) submitLocked(); } waitCopy(t); }
void shutdownUploader() { { std::lock_guard l(u.mutex); submitLocked(); } waitCopy(u.value); for (Batch& b : u.batches) b = {}; u.fence.Reset(); g.copyQueue.Reset(); CloseHandle(u.event); }
} // namespace core::rhi
