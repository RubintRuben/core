#include <atomic>
#include <thread>
#include "render/dlss.h"
#include "base/file.h"
#pragma warning(push, 0)
#include "nvsdk_ngx.h"
#include "nvsdk_ngx_helpers.h"
#include "nvsdk_ngx_helpers_d3d.h"
#include "nvsdk_ngx_helpers_dlssd.h"
#include "nvsdk_ngx_helpers_dlssd_d3d.h"
#pragma warning(pop)

namespace core::dlss {
static struct { bool ready = false, sr = false, rr = false; NVSDK_NGX_Parameter* params = nullptr; NVSDK_NGX_Handle* handle = nullptr; bool handleRR = false, light = false; Quality q = Quality::DLAA; u32 rw = 0, rh = 0, ow = 0, oh = 0; string status = "not initialised"; u32 failures = 0; } s;
static NVSDK_NGX_PerfQuality_Value perf(Quality q) { switch (q) { case Quality::DLAA: return NVSDK_NGX_PerfQuality_Value_DLAA; case Quality::Quality: return NVSDK_NGX_PerfQuality_Value_MaxQuality; case Quality::Balanced: return NVSDK_NGX_PerfQuality_Value_Balanced; case Quality::Performance: return NVSDK_NGX_PerfQuality_Value_MaxPerf; default: return NVSDK_NGX_PerfQuality_Value_UltraPerformance; } }
// NGX needs 2-3 seconds to start (it loads and verifies its libraries), so that happens on its own thread while everything else loads.
static std::thread g_init; static std::atomic<bool> g_done; static bool ready() { return g_done; }
void wait() { if (g_init.joinable()) g_init.join(); }
static void start(string dir) {
    if (!rhi::caps().nvidia) { s.status = "needs a GeForce RTX card"; return; } std::wstring wdir = widen(dir), data = widen(fs::join(fs::localAppData(), "ngx")); fs::createDirectories(narrow(data)); const wchar_t* paths[] = {wdir.c_str()}; NVSDK_NGX_FeatureCommonInfo info{}; info.PathListInfo = {paths, 1}; info.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_OFF;
    auto r = NVSDK_NGX_D3D12_Init_with_ProjectID("6f0f6b0e-5c1d-4a52-9d0f-c04ee9617e01", NVSDK_NGX_ENGINE_TYPE_CUSTOM, kEngineVersionString, data.c_str(), rhi::device(), &info); if (NVSDK_NGX_FAILED(r)) { s.status = format("NGX init failed (0x%08X)", unsigned(r)); CORE_WARN("DLSS: %s", s.status.c_str()); return; }
    s.ready = true; r = NVSDK_NGX_D3D12_GetCapabilityParameters(&s.params); if (NVSDK_NGX_FAILED(r)) { s.status = "NGX capability query failed"; return; }
    int sr = 0, rr = 0, upd = 0; s.params->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &sr); s.params->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_Available, &rr); s.params->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &upd); s.sr = sr; s.rr = rr; s.status = !sr ? (upd ? "the graphics driver is too old for DLSS" : "not supported on this system") : "ready"; CORE_INFO("DLSS Super Resolution: %s, Ray Reconstruction: %s", sr ? "available" : s.status.c_str(), rr ? "available" : "not available");
}
void init(const string& dir) { wait(); g_done = false; g_init = std::thread([dir] { start(dir); g_done = true; }); }
void release() { wait(); if (s.handle) { rhi::waitIdle(); NVSDK_NGX_D3D12_ReleaseFeature(s.handle); s.handle = nullptr; } }
void shutdown() { wait(); if (!s.ready) return; release(); if (s.params) NVSDK_NGX_D3D12_DestroyParameters(s.params); s.params = nullptr; NVSDK_NGX_D3D12_Shutdown1(rhi::device()); s.ready = s.sr = s.rr = false; }
bool available() { return ready() && s.sr; }
bool rrAvailable() { return ready() && s.rr; }
const string& status() { static const string starting = "starting"; return ready() ? s.status : starting; }
bool renderSize(Quality q, u32 ow, u32 oh, u32& w, u32& h) {
    if (!s.sr) return false; if (q == Quality::DLAA) { w = ow; h = oh; return true; } unsigned a = 0, b = 0, c = 0, d = 0, e = 0; float sharp = 0; auto r = NGX_DLSS_GET_OPTIMAL_SETTINGS(s.params, ow, oh, perf(q), &w, &h, &a, &b, &c, &d, &sharp); (void)e; return !NVSDK_NGX_FAILED(r) && w && h;
}
// The newest networks need the FP8 units of RTX 40 and later; older cards run the previous one in half the time. Ray Reconstruction gains nothing from its older presets.
static void choosePresets(bool light) {
    for (const char* m : {"DLAA", "Quality", "Balanced", "Performance", "UltraPerformance", "UltraQuality"})
        NVSDK_NGX_Parameter_SetUI(s.params, (string("DLSS.Hint.Render.Preset.") + m).c_str(), light ? NVSDK_NGX_DLSS_Hint_Render_Preset_K : NVSDK_NGX_DLSS_Hint_Render_Preset_Default);
}
bool evaluate(rhi::Cmd& c, bool rr, Quality q, bool light, const Inputs& in) {
    if (!(rr ? s.rr : s.sr)) return false; const u32 rw = in.color->width, rh = in.color->height, ow = in.output->width, oh = in.output->height; bool created = false;
    if (!s.handle || s.handleRR != rr || s.light != light || s.q != q || s.rw != rw || s.rh != rh || s.ow != ow || s.oh != oh) {
        if (s.handle) { NVSDK_NGX_Handle* old = s.handle; s.handle = nullptr; c.flush(); rhi::submitAndWait(); NVSDK_NGX_D3D12_ReleaseFeature(old); }
        int flags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted; NVSDK_NGX_Result r; c.flush(); choosePresets(light);
        if (rr) { NVSDK_NGX_DLSSD_Create_Params p{}; p.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified; p.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed; p.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_HW; p.InWidth = rw; p.InHeight = rh; p.InTargetWidth = ow; p.InTargetHeight = oh; p.InPerfQualityValue = perf(q); p.InFeatureCreateFlags = flags; r = NGX_D3D12_CREATE_DLSSD_EXT(c.list, 1, 1, &s.handle, s.params, &p); }
        else { NVSDK_NGX_DLSS_Create_Params p{}; p.Feature.InWidth = rw; p.Feature.InHeight = rh; p.Feature.InTargetWidth = ow; p.Feature.InTargetHeight = oh; p.Feature.InPerfQualityValue = perf(q); p.InFeatureCreateFlags = flags; r = NGX_D3D12_CREATE_DLSS_EXT(c.list, 1, 1, &s.handle, s.params, &p); }
        if (NVSDK_NGX_FAILED(r)) { s.handle = nullptr; (rr ? s.rr : s.sr) = false; CORE_ERROR("DLSS %s could not be created (0x%08X), falling back", rr ? "Ray Reconstruction" : "Super Resolution", unsigned(r)); return false; }
        s.handleRR = rr; s.light = light; s.q = q; s.rw = rw; s.rh = rh; s.ow = ow; s.oh = oh; created = true; CORE_INFO("DLSS %s: %ux%u -> %ux%u", rr ? "Ray Reconstruction" : "Super Resolution", rw, rh, ow, oh);
    }
    for (rhi::Texture* t : {in.color, in.depth, in.motion, in.diffuseAlbedo, in.specularAlbedo, in.normalRoughness, in.specularHit, in.exposureTex, in.reactive}) if (t) c.transition(*t, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); c.transition(*in.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.flush(); NVSDK_NGX_Result r;
    if (rr) {
        NVSDK_NGX_D3D12_DLSSD_Eval_Params p{}; p.pInColor = in.color->res.Get(); p.pInOutput = in.output->res.Get(); p.pInDepth = in.depth->res.Get(); p.pInMotionVectors = in.motion->res.Get(); p.pInDiffuseAlbedo = in.diffuseAlbedo->res.Get(); p.pInSpecularAlbedo = in.specularAlbedo->res.Get(); p.pInNormals = in.normalRoughness->res.Get(); p.pInRoughness = in.normalRoughness->res.Get(); p.pInSpecularHitDistance = in.specularHit->res.Get();
        mat4 v = transpose(in.worldToView), k = transpose(in.viewToClip); // NGX uses row vectors
        p.pInWorldToViewMatrix = &v.r[0].x; p.pInViewToClipMatrix = &k.r[0].x; p.InJitterOffsetX = in.jitterX; p.InJitterOffsetY = in.jitterY; p.InRenderSubrectDimensions = {rw, rh}; p.InReset = in.reset || created; p.InMVScaleX = p.InMVScaleY = 1; p.InPreExposure = in.exposure; p.InExposureScale = 1; p.InFrameTimeDeltaInMsec = in.frameMs; p.pInBiasCurrentColorMask = in.reactive ? in.reactive->res.Get() : nullptr; r = NGX_D3D12_EVALUATE_DLSSD_EXT(c.list, s.handle, s.params, &p);
    } else {
        NVSDK_NGX_D3D12_DLSS_Eval_Params p{}; p.Feature.pInColor = in.color->res.Get(); p.Feature.pInOutput = in.output->res.Get(); p.pInDepth = in.depth->res.Get(); p.pInMotionVectors = in.motion->res.Get(); p.InJitterOffsetX = in.jitterX; p.InJitterOffsetY = in.jitterY; p.InRenderSubrectDimensions = {rw, rh}; p.InReset = in.reset || created; p.InMVScaleX = p.InMVScaleY = 1; p.InPreExposure = in.exposure; p.InExposureScale = 1; p.pInExposureTexture = in.exposureTex ? in.exposureTex->res.Get() : nullptr; p.InFrameTimeDeltaInMsec = in.frameMs; p.pInBiasCurrentColorMask = in.reactive ? in.reactive->res.Get() : nullptr;
        r = NGX_D3D12_EVALUATE_DLSS_EXT(c.list, s.handle, s.params, &p);
    }
    if (NVSDK_NGX_FAILED(r)) { if (s.failures++ < 3) CORE_ERROR("DLSS evaluation failed (0x%08X)", unsigned(r)); return false; } return true;
}
} // namespace core::dlss
