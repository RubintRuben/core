#pragma once
#include "rhi/rhi.h"
#include "base/jobs.h"

namespace core::rhi {
struct Garbage { ComPtr<IUnknown> obj; u32 descriptor = kInvalid, rtv = kInvalid, dsv = kInvalid; };
struct DescriptorAllocator {
    ComPtr<ID3D12DescriptorHeap> heap; u32 stride = 0, capacity = 0, next = 0; vector<u32> freeList; std::mutex mutex;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu0{}; D3D12_GPU_DESCRIPTOR_HANDLE gpu0{};
    void init(ID3D12Device* d, D3D12_DESCRIPTOR_HEAP_TYPE type, u32 cap, bool visible);
    u32 alloc(); void free(u32 i);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(u32 i) const { return {cpu0.ptr + u64(i) * stride}; }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(u32 i) const { return {gpu0.ptr + u64(i) * stride}; }
};
struct UploadPage { Buffer buf; u64 used = 0; };
struct Frame {
    ComPtr<ID3D12CommandAllocator> alloc; u64 fence = 0; vector<Garbage> garbage; vector<UploadPage> pages; u32 page = 0;
    ComPtr<ID3D12QueryHeap> queries; Buffer queryReadback; u32 queryCount = 0;
    struct Timer { string name; u32 begin, end, depth; }; vector<Timer> timers;
};
struct State {
    DeviceDesc desc; DeviceCaps caps;
    ComPtr<IDXGIFactory7> factory; ComPtr<IDXGIAdapter4> adapter; ComPtr<ID3D12Device10> device;
    ComPtr<ID3D12CommandQueue> queue, copyQueue; ComPtr<ID3D12Fence> fence; HANDLE fenceEvent = nullptr; u64 fenceValue = 0;
    ComPtr<ID3D12GraphicsCommandList7> list; Cmd cmd; Frame frames[kFrames]; u64 frame = 0; bool inFrame = false;
    DescriptorAllocator views, rtvs, dsvs, clearViews; // clearViews: CPU-only heap needed by ClearUnorderedAccessView
    ComPtr<ID3D12RootSignature> root; ComPtr<ID3D12CommandSignature> sigDispatch, sigMesh;
    ComPtr<IDXGISwapChain4> swap; HANDLE swapWait = nullptr; Texture back[3]; u32 backCount = 3; bool vsync = true, tearing = false, waited = false; struct Pace { f64 period = 0; f32 step[64]{}, uneven = 0; u32 count = 0, refresh = 0; u64 time = 0; u32 at = 0; u32 interval = 1; f32 late = 0, slow = 0; f64 calm = 0, retry = 2, changed = 0, nominal = 0; f64 wait = 0; bool even = true; } pace;
    u64 tsFreq = 1; vector<TimerResult> timers; f32 gpuMs = 0, gpuBest = 1e9f; vector<u32> timerStack;
    std::mutex garbageMutex;
};
extern State g;
void initShaders(); void shutdownShaders();
void initUploader(); void shutdownUploader();
void check(HRESULT hr, const char* what);
} // namespace core::rhi
