// Core Engine - thin D3D12 layer. Bindless only: every shader reads resources through ResourceDescriptorHeap[index].
// One root signature for everything: b0 = 32 push constants, b1 = frame constants.
#pragma once
#include "base/math.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <mutex>

namespace core::rhi {
using Microsoft::WRL::ComPtr;
inline constexpr u32 kFrames = 2;            // frames in flight
inline constexpr u32 kInvalid = 0xFFFFFFFFu; // invalid descriptor index
inline constexpr u32 kPushDwords = 36;

struct DeviceCaps {
    string adapter; u64 vram = 0; bool nvidia = false, amd = false; bool raytracing = false; bool meshShaders = false; f32 rtTier = 0; bool enhancedReady = false;
};

// ---- resources --------------------------------------------------------------------------------------------------
struct Buffer {
    ComPtr<ID3D12Resource> res; u64 size = 0; u32 srv = kInvalid, uav = kInvalid; D3D12_GPU_VIRTUAL_ADDRESS va = 0; u8* mapped = nullptr;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    explicit operator bool() const { return res != nullptr; }
};
struct Texture {
    ComPtr<ID3D12Resource> res; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; u32 width = 0, height = 0, depth = 1, mips = 1;
    u32 srv = kInvalid; vector<u32> uav, mipSrv; u32 rtv = kInvalid, dsv = kInvalid;
    vector<D3D12_RESOURCE_STATES> state; // one entry, or one per mip while mips are in different states
    string name;
    explicit operator bool() const { return res != nullptr; }
};
enum class Memory : u8 { Gpu, Upload, Readback };
struct BufferDesc {
    u64 size = 0; Memory memory = Memory::Gpu; bool uav = false; bool accel = false; u32 stride = 0; // stride 0 = raw (ByteAddressBuffer), else StructuredBuffer
    bool noViews = false; const char* name = "buffer";
};
struct TextureDesc {
    u32 width = 1, height = 1, depth = 1, mips = 1; DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
    bool uav = false, rtv = false, dsv = false, mipViews = false, cube = false; bool shared = false; DXGI_FORMAT srvFormat = DXGI_FORMAT_UNKNOWN; const char* name = "texture";
};
CORE_API Buffer createBuffer(const BufferDesc& d);
CORE_API Texture createTexture(const TextureDesc& d);
CORE_API void destroy(Buffer& b);  // deferred until the GPU is done with it
CORE_API void destroy(Texture& t);
CORE_API void deferRelease(ComPtr<IUnknown> obj);
CORE_API D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle(u32 descriptor);
CORE_API D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle(u32 descriptor);
CORE_API u32 allocDescriptor();
CORE_API void freeDescriptor(u32 index); // deferred
CORE_API D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle(u32 index);
CORE_API D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle(u32 index);

// ---- shaders and pipelines --------------------------------------------------------------------------------------
struct Pipeline; // hot reloadable, owned by the shader library
struct MeshPipelineDesc {
    const char* file = ""; const char* ms = "msMain"; const char* ps = nullptr; const char* vs = nullptr; // vs instead of ms for classic draws
    vector<string> defines; vector<DXGI_FORMAT> rtv; DXGI_FORMAT dsv = DXGI_FORMAT_UNKNOWN;
    D3D12_CULL_MODE cull = D3D12_CULL_MODE_BACK; bool depthWrite = true; D3D12_COMPARISON_FUNC depthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL; bool blend = false; bool lines = false;
};
CORE_API Pipeline* computePipeline(const char* file, const char* entry = "main", vector<string> defines = {});
CORE_API ID3D12CommandSignature* meshSignature();
CORE_API Pipeline* graphicsPipeline(const MeshPipelineDesc& d);
CORE_API bool compilePipelines();            // compiles everything that is registered but not built, in parallel. false on error
CORE_API u32 reloadChangedShaders(bool look = true); // recompiles pipelines whose source or includes changed, in the background; returns how many were replaced now. Keeps the old one on error. look = false only collects finished work
CORE_API u32 shadersCompiling(f32* part = nullptr); // pipelines in the works, and how far they are
CORE_API void setProjectShaders(const string& file); // what #include "project/custom.hlsl" means; empty = no project shaders
CORE_API bool checkShader(const string& file, const char* entry, string& error); // compiles a compute shader without using it
CORE_API const string& lastShaderError(); CORE_API string shaderDir();
CORE_API bool exportShaders(const string& dir); // for packaged games; waits for the compiler
CORE_API ID3D12PipelineState* pso(Pipeline* p);

// ---- commands ---------------------------------------------------------------------------------------------------
class CORE_API Cmd {
public:
    ID3D12GraphicsCommandList7* list = nullptr;
    void transition(Texture& t, D3D12_RESOURCE_STATES s, u32 mip = ~0u);
    void transition(Buffer& b, D3D12_RESOURCE_STATES s);
    void uav(ID3D12Resource* r = nullptr); // UAV barrier
    void flush();
    void bindGlobals(D3D12_GPU_VIRTUAL_ADDRESS frameConstants);

    struct NoPush {}; // for passes without push constants
    template <class T> void compute(Pipeline* p, const T& push, u32 x, u32 y, u32 z = 1) { static_assert(std::is_class_v<T> && sizeof(T) <= kPushDwords * 4); if constexpr (std::is_empty_v<T>) dispatch(p, nullptr, 0, x, y, z); else { static_assert(sizeof(T) % 4 == 0); dispatch(p, &push, sizeof(T), x, y, z); } }
    template <class T> void computeIndirect(Pipeline* p, const T& push, Buffer& args, u64 offset) { static_assert(sizeof(T) % 4 == 0); computeIndirect(p, &push, sizeof(T), args, offset); }
    void dispatch(Pipeline* p, const void* push, u32 pushBytes, u32 x, u32 y, u32 z); void computeIndirect(Pipeline* p, const void* push, u32 pushBytes, Buffer& args, u64 offset);

    void beginRender(std::initializer_list<Texture*> colors, Texture* depth, bool clearDepth = false, const f32* clearColor = nullptr);
    void graphics(Pipeline* p, const void* push, u32 pushBytes);
    void viewport(u32 w, u32 h); void clearDepth(Texture& t, const D3D12_RECT* parts, u32 count);
    void meshIndirect(Buffer& args, u64 offset);
    void copyBuffer(Buffer& dst, u64 dstOffset, const Buffer& src, u64 srcOffset, u64 size);
    void upload(Buffer& dst, u64 dstOffset, const void* data, u64 size); // through the per-frame upload ring
    void clear(Texture& t, f32 r = 0, f32 g = 0, f32 b = 0, f32 a = 0);   // UAV clear, leaves the texture in UAV state
    void clear(Buffer& b, u32 value = 0);
    void beginTimer(const char* name); void endTimer();
private:
    vector<D3D12_RESOURCE_BARRIER> m_barriers;
};
struct GpuScope { Cmd& c; GpuScope(Cmd& cmd, const char* n) : c(cmd) { c.beginTimer(n); } ~GpuScope() { c.endTimer(); } };

struct UploadSlice { void* cpu; D3D12_GPU_VIRTUAL_ADDRESS gpu; ID3D12Resource* res; u64 offset; };
CORE_API UploadSlice allocUpload(u64 size, u64 align = 256); // valid for this frame only

// ---- device and frames ------------------------------------------------------------------------------------------
struct DeviceDesc { bool debugLayer = false; bool gpuValidation = false; string shaderDir; string shaderCacheDir; bool allowCompile = true; };
CORE_API void init(const DeviceDesc& d);
CORE_API void shutdown();
CORE_API const DeviceCaps& caps();
CORE_API ID3D12Device10* device();
CORE_API ID3D12CommandQueue* directQueue();
CORE_API Cmd& beginFrame();
CORE_API void endFrame();     // submits, signals the frame fence, presents if a swapchain is attached
CORE_API void endQuietly();   // the same without presenting: work outside of the pictures
CORE_API void submitAndWait(); // mid-frame: submits what was recorded so far and waits (tools, screenshots)
CORE_API void waitIdle();
CORE_API u64 frameIndex();
CORE_API u32 frameSlot();
CORE_API bool insideFrame();

CORE_API void attachSwapchain(void* hwnd, u32 w, u32 h);
CORE_API void resizeSwapchain(u32 w, u32 h);
CORE_API Texture* backbuffer(); // null when headless
CORE_API void setVsync(bool on);
CORE_API bool vsync();
CORE_API void setEvenPace(bool on); /* the editor shows as many pictures as it can */ CORE_API f64 paceSeconds(); // with v-sync: how long every picture stays on the screen, a whole number of screen refreshes; 0 = unknown, or the screen follows the game (G-Sync, FreeSync)
CORE_API void setGameStep(f32 seconds); // how far the game moved on for this picture
CORE_API f32 unevenMs(); // mean difference between that and the time the picture before it was really on the screen: 0 = perfectly smooth
CORE_API void waitForSwapchain(); // low latency: blocks until the swapchain accepts a new frame

// Asynchronous uploads on the copy queue. Thread safe.
CORE_API u64 uploadBufferAsync(Buffer& dst, u64 offset, const void* data, u64 size);
struct MipData { const void* data; u32 rowPitch; u32 rows; };
CORE_API u64 uploadTextureAsync(Texture& dst, span<const MipData> mips); // rowPitch = tightly packed source pitch
CORE_API u64 flushUploads();
CORE_API bool uploadDone(u64 ticket);
CORE_API void waitUpload(u64 ticket);

struct TimerResult { string name; f32 ms; u32 depth;  f32 best = 1e9f; /* fastest since resetGpuTimers(), not disturbed by other programs */ };
CORE_API const vector<TimerResult>& gpuTimers(); // smoothed
CORE_API void resetGpuTimers(); CORE_API f32 gpuFrameBestMs();
CORE_API f32 gpuFrameMs();
CORE_API bool readbackTexture(Texture& t, vector<u8>& out, u32& rowPitch); // blocking, tightly packed rows; call outside of a frame
CORE_API void memoryUsage(u64& used, u64& budget);
CORE_API u32 bytesPerBlock(DXGI_FORMAT f); // block for BC formats, texel otherwise
CORE_API bool isBlockCompressed(DXGI_FORMAT f);
} // namespace core::rhi
