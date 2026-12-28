#include "render/fsr.h"
#include "base/file.h"
#include <windows.h>
#pragma warning(push, 0)
#include "upscalers/include/ffx_upscale.h"
#include "api/include/dx12/ffx_api_dx12.h"
#pragma warning(pop)

namespace core::fsr {
static struct { string dir, version; HMODULE dll = nullptr; bool ok = false; ffxContext context = nullptr; u32 rw = 0, rh = 0, ow = 0, oh = 0, failures = 0; PfnFfxCreateContext create = nullptr; PfnFfxDestroyContext destroy = nullptr; PfnFfxQuery query = nullptr; PfnFfxDispatch dispatch = nullptr; } s;
void init(const string& dir) { s.dir = dir; s.ok = fs::exists(dir + "/amd_fidelityfx_loader_dx12.dll") && fs::exists(dir + "/amd_fidelityfx_upscaler_dx12.dll"); }
bool available() { return s.ok; }
const string& version() { return s.version; }
void release() { if (!s.context) return; rhi::waitIdle(); s.destroy(&s.context, nullptr); s.context = nullptr; }
void shutdown() { release(); if (s.dll) FreeLibrary(s.dll); s = {}; }
static bool fail(const string& why) { s.ok = false; CORE_WARN("FSR: %s, using the built-in upscaler", why.c_str()); return false; }
static bool load() {
    if (s.dll) return true; s.dll = LoadLibraryExW(widen(s.dir + "/amd_fidelityfx_loader_dx12.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS); if (!s.dll) return fail(format("cannot load the library (error %lu)", GetLastError()));
    s.create = PfnFfxCreateContext(GetProcAddress(s.dll, "ffxCreateContext")); s.destroy = PfnFfxDestroyContext(GetProcAddress(s.dll, "ffxDestroyContext")); s.query = PfnFfxQuery(GetProcAddress(s.dll, "ffxQuery")); s.dispatch = PfnFfxDispatch(GetProcAddress(s.dll, "ffxDispatch")); return s.create && s.destroy && s.query && s.dispatch ? true : fail("unknown library version");
}
static void message(uint32_t, const wchar_t* m) { CORE_WARN("FSR: %s", narrow(m).c_str()); }
static bool create(u32 rw, u32 rh, u32 ow, u32 oh) {
    ffxCreateBackendDX12Desc back{}; back.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; back.device = rhi::device(); ffxCreateContextDescUpscaleVersion ver{}; ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION; ver.header.pNext = &back.header; ver.version = FFX_UPSCALER_VERSION;
    ffxCreateContextDescUpscale d{}; d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; d.header.pNext = &ver.header; d.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE; d.maxRenderSize = {rw, rh}; d.maxUpscaleSize = {ow, oh}; d.fpMessage = message;
    if (auto r = s.create(&s.context, &d.header, nullptr); r != FFX_API_RETURN_OK) { s.context = nullptr; return fail(format("context creation failed (%u)", unsigned(r))); } s.rw = rw; s.rh = rh; s.ow = ow; s.oh = oh;
    ffxQueryGetProviderVersion v{}; v.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION; if (s.query(&s.context, &v.header) == FFX_API_RETURN_OK && v.versionName) s.version = v.versionName; CORE_INFO("FSR %s: %ux%u -> %ux%u", s.version.c_str(), rw, rh, ow, oh); return true;
}
bool evaluate(rhi::Cmd& c, const Inputs& in) {
    if (!s.ok || !load()) return false; const u32 rw = in.color->width, rh = in.color->height, ow = in.output->width, oh = in.output->height; bool created = false;
    if (!s.context || s.rw != rw || s.rh != rh || s.ow != ow || s.oh != oh) { if (s.context) { c.flush(); rhi::submitAndWait(); s.destroy(&s.context, nullptr); s.context = nullptr; } if (!create(rw, rh, ow, oh)) return false; created = true; }
    for (rhi::Texture* t : {in.color, in.depth, in.motion, in.exposureTex, in.reactive}) if (t) c.transition(*t, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); c.transition(*in.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.flush();
    ffxDispatchDescUpscale d{}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; d.commandList = c.list; auto res = [](rhi::Texture* t, u32 state = FFX_API_RESOURCE_STATE_COMPUTE_READ) { return ffxApiGetResourceDX12(t->res.Get(), state); };
    d.color = res(in.color); d.depth = res(in.depth); d.motionVectors = res(in.motion); d.exposure = res(in.exposureTex); if (in.reactive) d.reactive = res(in.reactive); d.output = res(in.output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS); d.jitterOffset = {in.jitterX, in.jitterY}; d.motionVectorScale = {1, 1}; d.renderSize = {rw, rh}; d.upscaleSize = {ow, oh};
    d.enableSharpening = in.sharpness > 0; d.sharpness = in.sharpness; d.frameTimeDelta = max(in.frameMs, 1.f); d.preExposure = in.exposure; d.reset = in.reset || created; d.cameraNear = FLT_MAX; d.cameraFar = in.nearPlane; /* swapped: inverted infinite depth */ d.cameraFovAngleVertical = in.fovY; d.viewSpaceToMetersFactor = 1;
    if (auto r = s.dispatch(&s.context, &d.header); r != FFX_API_RETURN_OK) { if (++s.failures > 3) return fail(format("dispatch failed (%u)", unsigned(r))); return false; } s.failures = 0; return true;
}
} // namespace core::fsr
