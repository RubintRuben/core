#include "rhi/rhi_internal.h"
#include "base/file.h"

namespace core::rhi {
State g;

static void dumpDred() {
    ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
    if (!g.device || FAILED(g.device.As(&dred))) return;
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 bc{};
    if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput1(&bc)))
        for (auto* n = bc.pHeadAutoBreadcrumbNode; n; n = n->pNext) {
            u32 done = n->pLastBreadcrumbValue ? *n->pLastBreadcrumbValue : 0;
            if (done == 0 || done >= n->BreadcrumbCount) continue;
            CORE_ERROR("DRED: list stopped at op %u of %u (op type %d)", done, n->BreadcrumbCount, int(n->pCommandHistory[done]));
            string at; vector<string> stack; for (u32 i = 0, k = 0; i <= done; i++) { if (n->pCommandHistory[i] == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT) { string name = "?"; for (; k < n->BreadcrumbContextsCount && n->pBreadcrumbContexts[k].BreadcrumbIndex <= i; k++) if (n->pBreadcrumbContexts[k].BreadcrumbIndex == i && n->pBreadcrumbContexts[k].pContextString) name = narrow(n->pBreadcrumbContexts[k].pContextString); stack.push_back(name + format(" (op %u)", i)); } else if (n->pCommandHistory[i] == D3D12_AUTO_BREADCRUMB_OP_ENDEVENT && !stack.empty()) stack.pop_back(); }
            { u32 begun = 0; for (u32 i = 0; i <= done; i++) begun += n->pCommandHistory[i] == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT; for (auto& f : g.frames) if (begun && begun <= f.timers.size()) { string all; for (u32 k = begun > 6 ? begun - 6 : 0; k < f.timers.size() && k < begun + 2; k++) all += format("%s%s (level %u)", all.empty() ? "" : ", ", f.timers[k].name.c_str(), f.timers[k].depth); CORE_ERROR("  the pass was \"%s\", number %u of %u: %s", f.timers[begun - 1].name.c_str(), begun, u32(f.timers.size()), all.c_str()); } } /* the names in the records themselves are missing on many drivers */ for (auto& x : stack) at += x + " > "; CORE_ERROR("  in pass: %s contexts %u", at.c_str(), n->BreadcrumbContextsCount); string ops; for (u32 i = done > 14 ? done - 14 : 0; i <= done && i < n->BreadcrumbCount; i++) ops += format("%d ", int(n->pCommandHistory[i])); CORE_ERROR("  last ops: %s", ops.c_str());
        }
    D3D12_DRED_PAGE_FAULT_OUTPUT1 pf{};
    if (SUCCEEDED(dred->GetPageFaultAllocationOutput1(&pf)) && pf.PageFaultVA) {
        CORE_ERROR("DRED: page fault at 0x%llx", pf.PageFaultVA);
        for (auto* n = pf.pHeadRecentFreedAllocationNode; n; n = n->pNext) CORE_ERROR("  recently freed: %s", n->ObjectNameA ? n->ObjectNameA : n->ObjectNameW ? narrow(n->ObjectNameW).c_str() : "?");
    }
}
void check(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DEVICE_RESET) {
        HRESULT why = g.device ? g.device->GetDeviceRemovedReason() : hr;
        dumpDred();
        fatal("The GPU device was lost during %s (reason 0x%08X). Try updating the graphics driver.", what, unsigned(why));
    }
    fatal("%s failed (0x%08X)", what, unsigned(hr));
}

void DescriptorAllocator::init(ID3D12Device* d, D3D12_DESCRIPTOR_HEAP_TYPE type, u32 cap, bool visible) {
    D3D12_DESCRIPTOR_HEAP_DESC h{type, cap, visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    check(d->CreateDescriptorHeap(&h, IID_PPV_ARGS(&heap)), "CreateDescriptorHeap");
    stride = d->GetDescriptorHandleIncrementSize(type); capacity = cap;
    cpu0 = heap->GetCPUDescriptorHandleForHeapStart(); if (visible) gpu0 = heap->GetGPUDescriptorHandleForHeapStart();
}
u32 DescriptorAllocator::alloc() {
    std::lock_guard l(mutex);
    if (!freeList.empty()) { u32 i = freeList.back(); freeList.pop_back(); return i; }
    CORE_CHECK(next < capacity, "descriptor heap exhausted (%u)", capacity);
    return next++;
}
void DescriptorAllocator::free(u32 i) { if (i == kInvalid) return; std::lock_guard l(mutex); freeList.push_back(i); }

static void CALLBACK debugMessage(D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY sev, D3D12_MESSAGE_ID id, LPCSTR text, void*) {
    if (sev <= D3D12_MESSAGE_SEVERITY_ERROR) CORE_ERROR("D3D12 #%d: %s", int(id), text);
    else if (sev == D3D12_MESSAGE_SEVERITY_WARNING) CORE_WARN("D3D12 #%d: %s", int(id), text);
}

static void createRootSignature() {
    D3D12_ROOT_PARAMETER1 p[2]{};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants = {0, 0, kPushDwords};
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[1].Descriptor = {1, 0, D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE};
    auto samp = [](u32 reg, D3D12_FILTER f, D3D12_TEXTURE_ADDRESS_MODE a) {
        D3D12_STATIC_SAMPLER_DESC s{}; s.Filter = f; s.AddressU = s.AddressV = s.AddressW = a; s.MaxAnisotropy = 8; s.MaxLOD = D3D12_FLOAT32_MAX; s.ShaderRegister = reg; s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER; return s; };
    D3D12_STATIC_SAMPLER_DESC s[] = {
        samp(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP), samp(1, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP),
        samp(2, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP), samp(3, D3D12_FILTER_ANISOTROPIC, D3D12_TEXTURE_ADDRESS_MODE_WRAP)};
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC d{}; d.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    d.Desc_1_1 = {2, p, _countof(s), s, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED};
    ComPtr<ID3DBlob> blob, err;
    HRESULT hr = D3D12SerializeVersionedRootSignature(&d, &blob, &err);
    CORE_CHECK(SUCCEEDED(hr), "root signature: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
    check(g.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&g.root)), "CreateRootSignature");
    D3D12_INDIRECT_ARGUMENT_DESC a{}; a.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
    D3D12_COMMAND_SIGNATURE_DESC cs{12, 1, &a, 0};
    check(g.device->CreateCommandSignature(&cs, nullptr, IID_PPV_ARGS(&g.sigDispatch)), "CreateCommandSignature");
    a.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
    check(g.device->CreateCommandSignature(&cs, nullptr, IID_PPV_ARGS(&g.sigMesh)), "CreateCommandSignature");
}

void init(const DeviceDesc& d) {
    g.desc = d;
    if (d.debugLayer) {
        ComPtr<ID3D12Debug5> dbg;
        HRESULT hr = D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)); if (SUCCEEDED(hr)) { dbg->EnableDebugLayer(); dbg->SetEnableAutoName(TRUE); if (d.gpuValidation) dbg->SetEnableGPUBasedValidation(TRUE); CORE_INFO("D3D12 debug layer on%s", d.gpuValidation ? " (GPU validation)" : ""); }
        else CORE_WARN("D3D12 debug layer is not available (0x%08X)", unsigned(hr));
        ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> dred;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dred)))) { dred->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON); dred->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON); dred->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON); }
    }
    if (!d.debugLayer || FAILED(CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG, IID_PPV_ARGS(&g.factory)))) check(CreateDXGIFactory2(0, IID_PPV_ARGS(&g.factory)), "CreateDXGIFactory2"); // the DXGI debug layer is an optional Windows feature
    ComPtr<IDXGIAdapter4> a; HRESULT lastErr = E_FAIL;
    for (u32 i = 0; g.factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC3 ad; a->GetDesc3(&ad);
        if (ad.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE) continue;
        lastErr = D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_12_1, IID_PPV_ARGS(&g.device));
        if (SUCCEEDED(lastErr)) { g.adapter = a; g.caps.adapter = narrow(ad.Description); g.caps.vram = ad.DedicatedVideoMemory; g.caps.nvidia = ad.VendorId == 0x10DE; g.caps.amd = ad.VendorId == 0x1002; break; }
    }
    CORE_CHECK(g.device, "No DirectX 12 capable graphics card was found (0x%08X). Please update the graphics driver.", unsigned(lastErr));

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{}; g.device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof o5);
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7{}; g.device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &o7, sizeof o7);
    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6}; g.device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof sm);
    g.caps.raytracing = o5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1; g.caps.rtTier = f32(o5.RaytracingTier) / 10.f; g.caps.meshShaders = o7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;
    CORE_CHECK(g.caps.raytracing && g.caps.meshShaders && sm.HighestShaderModel >= D3D_SHADER_MODEL_6_6,
        "This GPU (%s) does not support hardware ray tracing (DXR 1.1) and mesh shaders.\nA GeForce RTX 20, Radeon RX 6000, Intel Arc or newer card with an up to date driver is required.", g.caps.adapter.c_str());
    CORE_INFO("GPU: %s, %.1f GB, DXR tier %.1f", g.caps.adapter.c_str(), f64(g.caps.vram) / 1e9, g.caps.rtTier);
    if (d.debugLayer) {
        ComPtr<ID3D12InfoQueue1> q; DWORD cookie;
        if (SUCCEEDED(g.device.As(&q))) {
            D3D12_MESSAGE_ID deny[] = {D3D12_MESSAGE_ID_CREATERESOURCE_STATE_IGNORED, D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE, D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE};
            D3D12_INFO_QUEUE_FILTER f{}; f.DenyList.NumIDs = _countof(deny); f.DenyList.pIDList = deny; q->AddStorageFilterEntries(&f);
            q->RegisterMessageCallback(debugMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &cookie);
        }
    }
    D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_QUEUE_PRIORITY_NORMAL, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    check(g.device->CreateCommandQueue(&qd, IID_PPV_ARGS(&g.queue)), "CreateCommandQueue"); g.queue->SetName(L"direct");
    g.queue->GetTimestampFrequency(&g.tsFreq);
    check(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)), "CreateFence");
    g.fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g.views.init(g.device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 200000, true);
    g.clearViews.init(g.device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 200000, false); // mirrors `views`
    g.rtvs.init(g.device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 256, false);
    g.dsvs.init(g.device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 64, false);
    createRootSignature();
    for (Frame& f : g.frames) {
        check(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.alloc)), "CreateCommandAllocator");
        D3D12_QUERY_HEAP_DESC q{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 512, 0};
        check(g.device->CreateQueryHeap(&q, IID_PPV_ARGS(&f.queries)), "CreateQueryHeap");
        f.queryReadback = createBuffer({.size = 512 * 8, .memory = Memory::Readback, .noViews = true, .name = "timestamps"});
    }
    check(g.device->CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&g.list)), "CreateCommandList");
    g.cmd.list = g.list.Get();
    initUploader();
    initShaders();
}
void shutdown() {
    if (!g.device) return;
    waitIdle();
    shutdownUploader(); shutdownShaders();
    for (Texture& t : g.back) t = {};
    if (g.swapWait) CloseHandle(g.swapWait);
    if (g.swap) { g.swap->SetFullscreenState(FALSE, nullptr); g.swap.Reset(); }
    for (Frame& f : g.frames) { f.garbage.clear(); f.pages.clear(); f.queryReadback = {}; f.queries.Reset(); f.alloc.Reset(); }
    CloseHandle(g.fenceEvent);
    g.list.Reset(); g.root.Reset(); g.sigDispatch.Reset(); g.sigMesh.Reset(); g.fence.Reset(); g.queue.Reset(); g.adapter.Reset(); g.factory.Reset();
    g.views.heap.Reset(); g.clearViews.heap.Reset(); g.rtvs.heap.Reset(); g.dsvs.heap.Reset();
    g.device.Reset();
}
const DeviceCaps& caps() { return g.caps; }
ID3D12Device10* device() { return g.device.Get(); }
ID3D12CommandQueue* directQueue() { return g.queue.Get(); }
u64 frameIndex() { return g.frame; }
u32 frameSlot() { return u32(g.frame % kFrames); }
bool insideFrame() { return g.inFrame; }

// ---- descriptors --------------------------------------------------------------------------------------------------
u32 allocDescriptor() { return g.views.alloc(); }
D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle(u32 i) { return g.views.gpu(i); }
D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle(u32 i) { return g.views.cpu(i); }
D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle(u32 i) { return g.rtvs.cpu(i); }
D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle(u32 i) { return g.dsvs.cpu(i); }
static void trash(Garbage&& x) { std::lock_guard l(g.garbageMutex); g.frames[frameSlot()].garbage.push_back(std::move(x)); }
void freeDescriptor(u32 i) { if (i != kInvalid) trash({nullptr, i}); }
void deferRelease(ComPtr<IUnknown> o) { if (o) trash({std::move(o)}); }

u32 bytesPerBlock(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: case DXGI_FORMAT_BC4_UNORM: case DXGI_FORMAT_BC4_SNORM: case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_UNORM: case DXGI_FORMAT_R16G16B16A16_SNORM: case DXGI_FORMAT_R32G32_FLOAT: case DXGI_FORMAT_R32G32_UINT: return 8;
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: case DXGI_FORMAT_BC5_UNORM: case DXGI_FORMAT_BC5_SNORM: case DXGI_FORMAT_BC6H_UF16: case DXGI_FORMAT_BC6H_SF16: case DXGI_FORMAT_BC7_UNORM: case DXGI_FORMAT_BC7_UNORM_SRGB: case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R32G32B32A32_UINT: return 16;
    case DXGI_FORMAT_R8_UNORM: case DXGI_FORMAT_R8_UINT: return 1;
    case DXGI_FORMAT_R16_FLOAT: case DXGI_FORMAT_R16_UNORM: case DXGI_FORMAT_R8G8_UNORM: return 2;
    default: return 4;
    }
}
bool isBlockCompressed(DXGI_FORMAT f) { return (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB); }

// ---- resources ----------------------------------------------------------------------------------------------------
static void uavView(ID3D12Resource* r, const D3D12_UNORDERED_ACCESS_VIEW_DESC& d, u32 i) { g.device->CreateUnorderedAccessView(r, nullptr, &d, g.views.cpu(i)); g.device->CreateUnorderedAccessView(r, nullptr, &d, g.clearViews.cpu(i)); }

Buffer createBuffer(const BufferDesc& d) {
    Buffer b; b.size = alignUp<u64>(std::max<u64>(d.size, 16), 16);
    D3D12_HEAP_PROPERTIES hp{d.memory == Memory::Gpu ? D3D12_HEAP_TYPE_DEFAULT : d.memory == Memory::Upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC1 rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = b.size; rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (d.uav || d.accel) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (d.accel) rd.Flags |= D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE;
    b.state = d.accel ? D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE : d.memory == Memory::Upload ? D3D12_RESOURCE_STATE_GENERIC_READ : d.memory == Memory::Readback ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COMMON;
    D3D12_HEAP_FLAGS hf = d.memory == Memory::Gpu ? D3D12_HEAP_FLAG_CREATE_NOT_ZEROED : D3D12_HEAP_FLAG_NONE;
    HRESULT hr = g.device->CreateCommittedResource2(&hp, hf, &rd, b.state, nullptr, nullptr, IID_PPV_ARGS(&b.res));
    if (hr == DXGI_ERROR_DEVICE_REMOVED) check(hr, d.name); CORE_CHECK(SUCCEEDED(hr), "out of GPU memory creating buffer '%s' (%.1f MB, 0x%08X)", d.name, f64(b.size) / 1e6, unsigned(hr));
    b.res->SetName(widen(d.name).c_str()); b.va = b.res->GetGPUVirtualAddress();
    if (d.memory != Memory::Gpu) { D3D12_RANGE none{0, 0}; b.res->Map(0, d.memory == Memory::Upload ? &none : nullptr, reinterpret_cast<void**>(&b.mapped)); }
    if (d.noViews) return b;
    if (d.accel) {
        D3D12_SHADER_RESOURCE_VIEW_DESC s{}; s.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.RaytracingAccelerationStructure.Location = b.va;
        b.srv = allocDescriptor(); g.device->CreateShaderResourceView(nullptr, &s, g.views.cpu(b.srv)); return b;
    }
    if (d.memory != Memory::Readback) {
        D3D12_SHADER_RESOURCE_VIEW_DESC s{}; s.ViewDimension = D3D12_SRV_DIMENSION_BUFFER; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        s.Buffer.NumElements = u32(b.size / (d.stride ? d.stride : 4)); s.Buffer.StructureByteStride = d.stride;
        if (!d.stride) { s.Format = DXGI_FORMAT_R32_TYPELESS; s.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW; }
        b.srv = allocDescriptor(); g.device->CreateShaderResourceView(b.res.Get(), &s, g.views.cpu(b.srv));
    }
    if (d.uav) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC u{}; u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; u.Buffer.NumElements = u32(b.size / (d.stride ? d.stride : 4)); u.Buffer.StructureByteStride = d.stride;
        if (!d.stride) { u.Format = DXGI_FORMAT_R32_TYPELESS; u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW; }
        b.uav = allocDescriptor(); uavView(b.res.Get(), u, b.uav);
        if (d.stride) { // structured UAVs cannot be cleared: the CPU-side twin is a raw view
            u.Format = DXGI_FORMAT_R32_TYPELESS; u.Buffer.NumElements = u32(b.size / 4); u.Buffer.StructureByteStride = 0; u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            g.device->CreateUnorderedAccessView(b.res.Get(), nullptr, &u, g.clearViews.cpu(b.uav));
        }
    }
    return b;
}
Texture createTexture(const TextureDesc& d) {
    Texture t; t.format = d.format; t.width = d.width; t.height = d.height; t.depth = d.depth; t.mips = d.mips; t.name = d.name;
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT}; D3D12_RESOURCE_DESC1 rd{};
    rd.Dimension = d.depth > 1 && !d.cube ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = d.width; rd.Height = d.height; rd.DepthOrArraySize = u16(d.cube ? 6 : d.depth); rd.MipLevels = u16(d.mips); rd.Format = d.format; rd.SampleDesc.Count = 1;
    if (d.uav) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (d.rtv) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (d.dsv) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE cv{d.format}; // reverse Z clears to 0, colour targets to 0
    HRESULT hr = g.device->CreateCommittedResource2(&hp, D3D12_HEAP_FLAG_CREATE_NOT_ZEROED, &rd, D3D12_RESOURCE_STATE_COMMON, d.rtv || d.dsv ? &cv : nullptr, nullptr, IID_PPV_ARGS(&t.res));
    if (hr == DXGI_ERROR_DEVICE_REMOVED) check(hr, d.name); CORE_CHECK(SUCCEEDED(hr), "out of GPU memory creating texture '%s' (%ux%u, 0x%08X)", d.name, d.width, d.height, unsigned(hr));
    t.res->SetName(widen(d.name).c_str()); t.state = {D3D12_RESOURCE_STATE_COMMON};
    DXGI_FORMAT sf = d.srvFormat != DXGI_FORMAT_UNKNOWN ? d.srvFormat : d.format == DXGI_FORMAT_D32_FLOAT ? DXGI_FORMAT_R32_FLOAT : d.format;
    const bool is3d = rd.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    auto srv = [&](u32 mip, u32 count) {
        D3D12_SHADER_RESOURCE_VIEW_DESC s{}; s.Format = sf; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (d.cube) { s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE; s.TextureCube = {mip, count, 0}; }
        else if (is3d) { s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D; s.Texture3D = {mip, count, 0}; }
        else { s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Texture2D = {mip, count, 0, 0}; }
        u32 i = allocDescriptor(); g.device->CreateShaderResourceView(t.res.Get(), &s, g.views.cpu(i)); return i; };
    t.srv = srv(0, d.mips);
    if (d.mipViews) for (u32 m = 0; m < d.mips; m++) t.mipSrv.push_back(srv(m, 1));
    if (d.uav) for (u32 m = 0; m < (d.mipViews ? d.mips : 1); m++) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC u{}; u.Format = sf;
        if (is3d) { u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D; u.Texture3D = {m, 0, u32(-1)}; } else { u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; u.Texture2D = {m, 0}; }
        u32 i = allocDescriptor(); uavView(t.res.Get(), u, i); t.uav.push_back(i);
    }
    if (d.rtv) { t.rtv = g.rtvs.alloc(); g.device->CreateRenderTargetView(t.res.Get(), nullptr, g.rtvs.cpu(t.rtv)); }
    if (d.dsv) { t.dsv = g.dsvs.alloc(); g.device->CreateDepthStencilView(t.res.Get(), nullptr, g.dsvs.cpu(t.dsv)); }
    return t;
}
void destroy(Buffer& b) { if (b.res) { trash({b.res}); freeDescriptor(b.srv); freeDescriptor(b.uav); } b = {}; }
void destroy(Texture& t) {
    if (t.res) { trash({t.res}); freeDescriptor(t.srv); for (u32 i : t.uav) freeDescriptor(i); for (u32 i : t.mipSrv) freeDescriptor(i); if (t.rtv != kInvalid) trash({nullptr, kInvalid, t.rtv}); if (t.dsv != kInvalid) trash({nullptr, kInvalid, kInvalid, t.dsv}); }
    t = {};
}

// ---- frame --------------------------------------------------------------------------------------------------------
static void waitFence(u64 v) { // a card that is only slow, because a game beside this one takes all of it, is waited for: what it still reads must not be written over
    for (bool told = false;;) {
        const u64 now = g.fence->GetCompletedValue(); if (now == ~0ull) check(g.device->GetDeviceRemovedReason(), "frame"); if (now >= v) return;
        check(g.fence->SetEventOnCompletion(v, g.fenceEvent), "SetEventOnCompletion"); if (WaitForSingleObject(g.fenceEvent, 8000) != WAIT_TIMEOUT) continue;
        check(g.device->GetDeviceRemovedReason(), "GPU wait"); if (!told) CORE_WARN("The graphics card has not finished a picture for 8 seconds: another program probably needs all of it"); told = true;
    }
}
static void collect(Frame& f) {
    vector<Garbage> dead; { std::lock_guard l(g.garbageMutex); dead.swap(f.garbage); }
    for (Garbage& x : dead) { g.views.free(x.descriptor); g.rtvs.free(x.rtv); g.dsvs.free(x.dsv); }
}
void waitIdle() {
    g.queue->Signal(g.fence.Get(), ++g.fenceValue); waitFence(g.fenceValue);
    if (!g.inFrame) for (Frame& f : g.frames) collect(f);
}
static void resolveTimers(Frame& f) {
    if (!f.queryCount) return;
    const u64* q = reinterpret_cast<const u64*>(f.queryReadback.mapped); const f64 toMs = 1000.0 / f64(g.tsFreq);
    vector<TimerResult> out; f32 total = 0;
    for (auto& t : f.timers) {
        f32 ms = q[t.end] >= q[t.begin] ? f32(f64(q[t.end] - q[t.begin]) * toMs) : 0;
        if (t.depth == 0) total += ms;
        auto same = [&](const TimerResult& r) { return r.name == t.name && r.depth == t.depth; };
        if (auto dup = std::find_if(out.begin(), out.end(), same); dup != out.end()) { dup->ms += ms; continue; } // same scope twice in a frame: sum
        out.push_back({t.name, ms, t.depth});
    }
    for (auto& r : out) r.best = r.ms; for (auto& r : out) for (auto& o : g.timers) if (o.name == r.name && o.depth == r.depth) { r.best = min(o.best, r.ms); r.ms = lerp(o.ms, r.ms, .1f); break; }
    g.timers = std::move(out); g.gpuMs = g.gpuMs > 0 ? lerp(g.gpuMs, total, .1f) : total; g.gpuBest = min(g.gpuBest, total);
}
static void openList(Frame& f) {
    check(g.list->Reset(f.alloc.Get(), nullptr), "command list reset");
    ID3D12DescriptorHeap* h = g.views.heap.Get(); g.list->SetDescriptorHeaps(1, &h);
}
Cmd& beginFrame() {
    CORE_CHECK(!g.inFrame, "beginFrame called twice");
    g.frame++;
    Frame& f = g.frames[frameSlot()];
    waitFence(f.fence);
    collect(f); resolveTimers(f);
    for (auto& p : f.pages) p.used = 0;
    f.page = 0; f.queryCount = 0; f.timers.clear(); g.timerStack.clear();
    check(f.alloc->Reset(), "command allocator reset");
    openList(f); g.inFrame = true;
    return g.cmd;
}
static void submit() {
    g.cmd.flush(); check(g.list->Close(), "command list close");
    ID3D12CommandList* l = g.list.Get(); g.queue->ExecuteCommandLists(1, &l);
}
void submitAndWait() { submit(); waitIdle(); openList(g.frames[frameSlot()]); }
// A picture that is ready between two refreshes of the screen waits for the next one. At 100 fps on a 144 Hz screen some stay for one refresh and some for two, and movements tremble a little.
// Where it costs next to nothing (work of 13 ms, two refreshes of 6.9 ms), and where 60 and more are left (an even 71 instead of a trembling 94), all of them stay equally long. Never at the price of many pictures: 63 fps are better than an even 48
static bool ownPace() { const auto& p = g.pace; return p.period && p.nominal && p.period > p.nominal * 1.15; }
f64 paceSeconds() { const auto& p = g.pace; return g.vsync && p.period && !ownPace() && (p.interval > 1 || p.slow < p.period * 950) ? p.period * p.interval : 0; }
void setEvenPace(bool on) { g.pace.even = on; }
static void keepPace(u32 refreshes, u32 pictures) {
    auto& p = g.pace; const f64 now = timeSeconds(); static f64 last = now; const f32 dt = f32(min(now - last, .1)); last = now; p.slow = max(g.gpuMs, p.slow - dt * 2); if (!g.vsync || !p.even || ownPace()) { p.interval = 1; p.late = 0; return; } if (now - p.changed < .15) return; // what was on its way still has the old pace
    const f32 one = f32(p.period * 1000); const u32 need = u32(std::ceil(p.slow * 1.05f / one)), want = need >= 2 && need <= 4 && f32(need) * one < p.slow * (f32(need) * one > 16.8f ? 1.17f : p.interval == need ? 1.6f : 1.4f) /* not back and forth at the limit */ && now > p.wait ? need : 1; if (p.interval > 1) p.late += (saturate(f32(refreshes) / f32(pictures) - f32(p.interval)) - p.late) * (1 - std::pow(.94f, f32(pictures)));
    if (p.interval > 1 && p.late > .2f) { /* something else holds it up */ p.retry = now - p.changed < 4 ? min(p.retry * 2, 120.) : 5; p.wait = now + p.retry; p.interval = 1; p.late = 0; p.changed = p.calm = now; return; }
    if (want == p.interval) p.calm = now; else if (now - p.calm > .5) { p.interval = want; p.late = 0; p.changed = p.calm = now; }
}
// When did the pictures really appear? Windows tells the number of the screen refresh at which each of them was shown
static f32 s_gameStep = 0; void setGameStep(f32 s) { s_gameStep = s; } f32 unevenMs() { return g.pace.uneven; }
static void measurePace() {
    auto& p = g.pace; UINT id = 0; if (FAILED(g.swap->GetLastPresentCount(&id))) return; p.step[id % 64] = s_gameStep; DXGI_FRAME_STATISTICS s; if (FAILED(g.swap->GetFrameStatistics(&s)) || !s.SyncQPCTime.QuadPart) { p.count = 0; return; }
    static LARGE_INTEGER f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q; }(); if (p.time && s.SyncRefreshCount > p.at && s.SyncRefreshCount - p.at < 1000) { const f64 one = f64(s.SyncQPCTime.QuadPart - p.time) / f.QuadPart / (s.SyncRefreshCount - p.at); if (one > .001 && one < .05) p.period = p.period ? p.period + (one - p.period) * .02 : one; } p.time = s.SyncQPCTime.QuadPart; p.at = s.SyncRefreshCount;
    if (const u32 n = p.count ? s.PresentCount - p.count : 0; n > 0 && n < 60 && p.period) { /* Windows does not tell about every single one */ const u32 r = s.PresentRefreshCount - p.refresh; keepPace(r, n); f32 step = 0; for (u32 i = 0; i < n; i++) step += p.step[(s.PresentCount - i) % 64]; const f32 shown = f32(r * p.period); if (shown < .2f * n) p.uneven += (std::fabs(shown - step) / n * 1000 - p.uneven) * .05f; if (static FILE* log = [] { const char* v = getenv("CORE_PACE"); return v ? fopen(v, "w") : nullptr; }()) fprintf(log, "%u,%.3f,%.3f,%.3f\n", n, shown * 1000, step * 1000, p.period * 1000), fflush(log); } if (s.PresentCount != p.count) p.count = s.PresentCount, p.refresh = s.PresentRefreshCount;
}
void endFrame() {
    Frame& f = g.frames[frameSlot()];
    if (Texture* b = backbuffer()) g.cmd.transition(*b, D3D12_RESOURCE_STATE_PRESENT);
    g.cmd.flush();
    if (f.queryCount) g.list->ResolveQueryData(f.queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, f.queryCount, f.queryReadback.res.Get(), 0);
    submit();
    if (g.swap) { g.waited = false; HRESULT hr = g.swap->Present(g.vsync ? g.pace.interval : 0, !g.vsync && g.tearing ? DXGI_PRESENT_ALLOW_TEARING : 0); if (FAILED(hr)) check(hr, "Present"); }
    g.queue->Signal(g.fence.Get(), ++g.fenceValue); f.fence = g.fenceValue; g.inFrame = false; if (g.swap) measurePace();
}
UploadSlice allocUpload(u64 size, u64 align) {
    Frame& f = g.frames[frameSlot()];
    for (;; f.page++) {
        if (f.page == f.pages.size()) f.pages.push_back({createBuffer({.size = std::max<u64>(size + align, 16ull << 20), .memory = Memory::Upload, .noViews = true, .name = "upload ring"}), 0});
        UploadPage& p = f.pages[f.page]; u64 at = alignUp(p.used, align);
        if (at + size <= p.buf.size) { p.used = at + size; return {p.buf.mapped + at, p.buf.va + at, p.buf.res.Get(), at}; }
    }
}

// ---- swapchain ----------------------------------------------------------------------------------------------------
static void acquireBackbuffers() {
    DXGI_SWAP_CHAIN_DESC1 d; g.swap->GetDesc1(&d);
    for (u32 i = 0; i < g.backCount; i++) {
        Texture& t = g.back[i]; if (t.rtv == kInvalid) t.rtv = g.rtvs.alloc();
        check(g.swap->GetBuffer(i, IID_PPV_ARGS(&t.res)), "GetBuffer"); t.format = d.Format; t.width = d.Width; t.height = d.Height; t.state = {D3D12_RESOURCE_STATE_PRESENT};
        g.device->CreateRenderTargetView(t.res.Get(), nullptr, g.rtvs.cpu(t.rtv));
    }
}
static UINT swapFlags() { return DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (g.tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0); }
void attachSwapchain(void* hwnd, u32 w, u32 h) {
    BOOL tear = FALSE; g.factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof tear); g.tearing = tear;
    DXGI_SWAP_CHAIN_DESC1 d{}; d.Width = w; d.Height = h; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = g.backCount; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Flags = swapFlags();
    ComPtr<IDXGISwapChain1> s; check(g.factory->CreateSwapChainForHwnd(g.queue.Get(), HWND(hwnd), &d, nullptr, nullptr, &s), "CreateSwapChainForHwnd");
    check(s.As(&g.swap), "IDXGISwapChain4"); g.factory->MakeWindowAssociation(HWND(hwnd), DXGI_MWA_NO_ALT_ENTER);
    g.swap->SetMaximumFrameLatency(2); /* with 1 the graphics card waits for the screen after every frame: 9 ms of work gave 71 instead of 105 fps at 143 Hz */ g.swapWait = g.swap->GetFrameLatencyWaitableObject(); { MONITORINFOEXW m; m.cbSize = sizeof m; DEVMODEW v{}; v.dmSize = sizeof v; if (GetMonitorInfoW(MonitorFromWindow(HWND(hwnd), MONITOR_DEFAULTTONEAREST), &m) && EnumDisplaySettingsW(m.szDevice, ENUM_CURRENT_SETTINGS, &v) && v.dmDisplayFrequency > 1) g.pace.nominal = 1. / v.dmDisplayFrequency; }
    acquireBackbuffers();
}
void resizeSwapchain(u32 w, u32 h) {
    if (!g.swap || !w || !h || (g.back[0].width == w && g.back[0].height == h)) return;
    waitIdle(); for (auto& b : g.back) b.res.Reset();
    check(g.swap->ResizeBuffers(g.backCount, w, h, DXGI_FORMAT_UNKNOWN, swapFlags()), "ResizeBuffers"); acquireBackbuffers();
}
Texture* backbuffer() { return g.swap ? &g.back[g.swap->GetCurrentBackBufferIndex()] : nullptr; }
void setVsync(bool on) { g.vsync = on; }
bool vsync() { return g.vsync; }
void waitForSwapchain() { if (g.swapWait && !g.waited) WaitForSingleObjectEx(g.swapWait, 200, TRUE), g.waited = true; }

const vector<TimerResult>& gpuTimers() { return g.timers; }
void resetGpuTimers() { for (auto& t : g.timers) t.best = 1e9f; g.gpuBest = 1e9f; } f32 gpuFrameBestMs() { return g.gpuBest; }
f32 gpuFrameMs() { return g.gpuMs; }
void memoryUsage(u64& used, u64& budget) { DXGI_QUERY_VIDEO_MEMORY_INFO i{}; g.adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &i); used = i.CurrentUsage; budget = i.Budget; }

bool readbackTexture(Texture& t, vector<u8>& out, u32& rowPitch) {
    CORE_CHECK(!g.inFrame, "readbackTexture inside a frame");
    D3D12_RESOURCE_DESC rd = t.res->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; u64 total;
    g.device->GetCopyableFootprints(&rd, 0, 1, 0, &fp, nullptr, nullptr, &total);
    Buffer rb = createBuffer({.size = total, .memory = Memory::Readback, .noViews = true, .name = "readback"});
    Cmd& c = beginFrame(); auto prev = t.state[0];
    c.transition(t, D3D12_RESOURCE_STATE_COPY_SOURCE); c.flush();
    D3D12_TEXTURE_COPY_LOCATION dst{rb.res.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}, src{t.res.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}; dst.PlacedFootprint = fp;
    c.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); c.transition(t, prev); submitAndWait();
    rowPitch = t.width * bytesPerBlock(t.format); out.resize(size_t(rowPitch) * t.height);
    for (u32 y = 0; y < t.height; y++) memcpy(out.data() + size_t(y) * rowPitch, rb.mapped + u64(y) * fp.Footprint.RowPitch, rowPitch);
    destroy(rb);
    endQuietly(); return true;
}
void endQuietly() { submit(); g.queue->Signal(g.fence.Get(), ++g.fenceValue); g.frames[frameSlot()].fence = g.fenceValue; g.inFrame = false; }
} // namespace core::rhi
