// Core Engine - the renderer. One view at a time: World in, tone mapped image out.
#pragma once
#include "render/scene.h"
#include "render/dlss.h"
#include "render/particles.h"
#include "render/sprites.h"
#include "render/effects.h"
#include "render/outdoors.h"

namespace core {
enum class Upscaler : i32 { DLSS, TAA, None, FSR };
struct RenderSettings {
    i32 lighting = 0; /* 0 rays, 1 shadow maps and what the picture knows */ i32 shadowQuality = 1; i32 rays = 2; /* 0 one path per pixel, 1 for half of them, 2 for half or a quarter */ i32 upscaler = 0; i32 quality = 3; /* dlss::Quality, also sets the scale of the TAA upscaler */ i32 denoiser = 0; /* 0 auto, 1 DLSS Ray Reconstruction, 2 built-in, 3 none */ i32 dlssModel = 0; /* of Super Resolution: 0 auto, 1 light, 2 best */
    bool referenceMode = false; /* progressive path tracing */ i32 maxBounces = 8; i32 spatialReuse = 1; f32 radianceCellSize = .15f; i32 debugView = 0; /* 0 final, 1 albedo, 2 normal, 3 roughness, 4 metallic, 5 diffuse, 6 specular, 7 depth, 8 lighting only */
};
CORE_API const ComponentType& renderSettingsType(); // reflection
struct View { float3 position; quat rotation; f32 fov = 60, nearPlane = .05f; u32 width = 0, height = 0; f32 dt = 0, time = 0; bool cut = false; f32 grid = 0; bool outline = false; bool animate = false; f32 particleDt = 0; };
struct RenderStats { u32 renderW = 0, renderH = 0, displayW = 0, displayH = 0; bool rayReconstruction = false, dlss = false; const char* upscaler = ""; f32 exposure = 1, ev100 = 0; u32 referenceSamples = 0; f32 cacheUsed = 0, cacheFull = 0; /* share of the light cache in use, and of its places with no room for more */ u32 visibleMeshlets = 0, particles = 0, sprites = 0; };
struct PickResult { bool done = false; Entity entity; float3 position; };

class CORE_API Renderer : NoCopy {
public:
    i32 upscaler() const { return m_upscaler; } // the one in use: settings.upscaler unless DLSS is missing
    Renderer(); ~Renderer();
    RenderScene& scene() { return *m_scene; }
    rhi::Texture* render(rhi::Cmd& c, World& w, const View& v); // records everything; returns the display texture (RGBA8, UAV + SRV)
    rhi::Texture* output() { return &t_output; }
    void resetHistory() { m_reset = true; }
    Particles& particles() { return *m_particles; }
    void requestPick(u32 x, u32 y) { m_pickX = x; m_pickY = y; m_pickState = 1; m_pick = {}; } // display pixels
    const PickResult& pick() const { return m_pick; }
    float3 rayDirection(const View& v, f32 x, f32 y) const; // through a display pixel
    const mat4& clipMatrix() const { return m_fc.worldToClipNoJitter; } // of the last rendered frame
    RenderSettings settings; const RenderStats& stats() const { return m_stats; }
private:
    void resize(u32 rw, u32 rh, u32 dw, u32 dh); void frameConstants(World& w, const View& v); void skyPass(rhi::Cmd& c); void visibility(rhi::Cmd& c); void buildHzb(rhi::Cmd& c); void denoise(rhi::Cmd& c); rhi::Texture* sunShadow(rhi::Cmd& c, bool filter); void post(rhi::Cmd& c, const View& v); void updateExposure(f32 dt);
    std::unique_ptr<RenderScene> m_scene; std::unique_ptr<Particles> m_particles; std::unique_ptr<Sprites> m_sprites; bool m_flat = false; rhi::Texture* render2D(rhi::Cmd& c, World& w, const View& v); std::unique_ptr<Effects> m_effects; std::unique_ptr<Shadows> m_shadows; std::unique_ptr<Weather> m_weather; bool m_fast = false, m_wasFast = false; rhi::Texture t_visGlass, t_behindDepth, t_glassNormal; bool m_over = false, m_wasOver = false; /* water and glass over the finished picture */ gpu::FrameConstants m_fc{}; D3D12_GPU_VIRTUAL_ADDRESS m_fcVa = 0; RenderStats m_stats; Environment m_env; PostProcess m_post; size_t m_settingsCount = 0; mat4 m_view, m_proj;
    rhi::Texture t_sunRaw, t_sunWork, t_sunTiles, t_sun[2], t_guide, t_vis, t_depth, t_hzb, t_albedo, t_normal[2], t_material, t_emissive, t_viewDepth[2], t_motion, t_diffuse, t_specular, t_reservoir[2], t_histD[2], t_histS[2], t_moments[2], t_filterD, t_filterS, t_color, t_guideD, t_guideS, t_guideN, t_guideH, t_upscaled[2], t_bloom, t_output, t_exposure, t_transmittance, t_multi, t_skyView, t_accum, t_mask, t_outline[2];
    rhi::Buffer b_counters, b_args, b_chunks, b_visible, b_occluded, b_histogram, b_histogramRead[rhi::kFrames], b_pick, b_pickRead[rhi::kFrames], b_lightTiles, b_rayList, b_rayArgs, b_cacheColors, b_cacheKeys, b_cacheAccum, b_cacheRadiance, b_countersRead[rhi::kFrames], b_exposureUp;
    // probes on the screen that gather the light of other surfaces, see passes/gather.hlsl
    rhi::Texture t_probes[2], t_probeLink, t_probeRad[2], t_probeCount[2], t_probePeak[2], t_probeFilter[2], t_probeLight, t_probeLobe, t_giD[2], t_giS[2]; rhi::Texture t_probeCalm[2], t_probeGuide, t_probePairs[2]; rhi::Buffer b_probeAims, b_probeHits[2]; u32 m_probeJitter[2] = {}; void gather(rhi::Cmd& c);
    float3 m_eye; f32 m_step = 0; u32 m_young = 0; bool m_reset = true, m_hzbValid = false, m_cacheCleared = false, m_rrActive = false, m_dlssActive = false, m_fsrActive = false, m_wasReference = false, m_oldRtx = false; i32 m_upscaler = 0; u64 m_skyKey = 0; u32 m_frame = 0, m_samples = 0, m_ping = 0; f32 m_exposure = 1, m_prevExposure = 1, m_adapted = -1, m_daylight = 0; float4 m_knownSun{}; u64 m_refKey = 0; mat4 m_prevView; f32 m_jx = 0, m_jy = 0;
    u32 m_pickX = 0, m_pickY = 0, m_pickState = 0, m_pickSlot = 0; PickResult m_pick; bool m_histogramValid[rhi::kFrames] = {}; float3 m_skyIrradiance; TextureAsset* m_skyMap = nullptr;
};
} // namespace core
