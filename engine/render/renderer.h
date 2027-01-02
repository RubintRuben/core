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
    bool referenceMode = false; /* progressive path tracing */ i32 maxBounces = 8; f32 radianceCellSize = .15f; i32 debugView = 0; /* 0 final, 1 albedo, 2 normal, 3 roughness, 4 metallic, 5 diffuse, 6 specular, 7 depth, 8 lighting only */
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
    bool learning(f32& part) const { part = min(m_sinceNew / 12, .97f); return m_hold && !m_loaded && m_sinceNew > 1 && m_fieldOf == m_generation; } // the light of a level that has never been opened before: the picture stands still for some seconds
    bool holding() const { return m_hold; } /* the light of a new scene is being worked out, the picture is still the last one */ rhi::Texture* output() { return &t_output; }
    void finishLight(); // before the program ends
    string lightFile, m_fieldFile; u32 lightSave = 0; // where the light of this scene is kept between two starts; the time to write it: 0 never, 1 now, 2 only when there was none
    void resetHistory() { m_reset = true; } void relearn() { m_reset = true; m_cacheCleared = false; } /* the light too: things look different now */
    Particles& particles() { return *m_particles; }
    void requestPick(u32 x, u32 y) { m_pickX = x; m_pickY = y; m_pickState = 1; m_pick = {}; } // display pixels
    const PickResult& pick() const { return m_pick; }
    float3 rayDirection(const View& v, f32 x, f32 y) const; // through a display pixel
    const mat4& clipMatrix() const { return m_fc.worldToClipNoJitter; } // of the last rendered frame
    RenderSettings settings; const RenderStats& stats() const { return m_stats; }
private:
    void resize(u32 rw, u32 rh, u32 dw, u32 dh); void frameConstants(World& w, const View& v); void skyPass(rhi::Cmd& c); void visibility(rhi::Cmd& c); void buildHzb(rhi::Cmd& c); void denoise(rhi::Cmd& c); rhi::Texture* sunShadow(rhi::Cmd& c, bool filter); u32 lamps(rhi::Cmd& c, bool filter); void post(rhi::Cmd& c, const View& v); void updateExposure(f32 dt);
    std::unique_ptr<RenderScene> m_scene; std::unique_ptr<Particles> m_particles; std::unique_ptr<Sprites> m_sprites; bool m_flat = false; rhi::Texture* render2D(rhi::Cmd& c, World& w, const View& v); std::unique_ptr<Effects> m_effects; std::unique_ptr<Shadows> m_shadows; std::unique_ptr<Weather> m_weather; bool m_fast = false, m_wasFast = false; rhi::Texture t_visGlass, t_behindDepth, t_glassNormal, t_glassMirror[2], t_glassLit[2]; bool m_glassSteady = false; bool m_over = false, m_wasOver = false; /* water and glass over the finished picture */ gpu::FrameConstants m_fc{}; D3D12_GPU_VIRTUAL_ADDRESS m_fcVa = 0; RenderStats m_stats; Environment m_env; PostProcess m_post; size_t m_settingsCount = 0; mat4 m_view, m_proj;
    rhi::Texture t_sunRaw, t_sunWork, t_sunTiles, t_sun[2], t_guide, t_vis, t_depth, t_hzb, t_albedo, t_normal[2], t_material, t_emissive, t_viewDepth[2], t_motion, t_shifted, t_diffuse, t_specular, t_lampHistA[2], t_lampHistB[2], t_lampA[2], t_lampB[2], t_lightA, t_lightB, t_histD[2], t_histS[2], t_moments[2], t_filterD, t_filterS, t_color, t_guideD, t_guideS, t_guideN, t_guideH, t_upscaled[2], t_bloom, t_output, t_exposure, t_transmittance, t_multi, t_skyView, t_accum, t_mask, t_outline[2];
    rhi::Buffer b_counters, b_args, b_chunks, b_visible, b_occluded, b_histogram, b_histogramRead[rhi::kFrames], b_pick, b_pickRead[rhi::kFrames], b_lightTiles, b_nearTiles, b_rayList, b_rayArgs, b_cacheColors, b_cachePlaces, b_albumOf, b_album, b_albumLight, b_cacheBeacons, b_tendList, b_tendState, b_cacheKeys, b_cacheAccum, b_cacheRadiance, b_countersRead[rhi::kFrames], b_exposureUp;
    // probes on the screen that gather the light of other surfaces, see passes/gather.hlsl
    rhi::Texture t_probes[2], t_probeLink, t_probeBeacon, t_probeWhen, t_probeFirst, t_probeRad[2], t_probeCount[2], t_probePeak[2], t_probeFilter[2], t_probeLight, t_probeLobe, t_giD[2], t_giS[2]; rhi::Texture t_probeCalm[2], t_probeGuide, t_probePairs[2]; rhi::Buffer b_airLight, b_probeAims, b_probeBorn, b_bornArgs, b_probeHits[2]; u32 m_probeJitter[2] = {}; void gather(rhi::Cmd& c); void learn(rhi::Cmd& c, bool pages); void fetchPages(rhi::Cmd& c);
    struct FieldLevel { float3 origin; f32 cell; u32 dims[3], first; } m_field[2]; void stored(rhi::Cmd& c); void layField(World& w, float3 eye); rhi::Texture t_fieldRad, t_fieldPeak, t_fieldDist, t_fieldLight, t_fieldShine, t_fieldSeen, t_fieldHits; rhi::Buffer b_fieldList, b_fieldState, b_fieldLevels; bool touchedNow(float4& at); vector<float4> m_again; size_t m_againAt = 0; u32 m_againPass = 0, m_lateEv = 0, m_lost = 0, m_lostKnown = 0, m_well = 0, m_wellKnown = 0, m_doneFor = 0; u32 m_fieldCount = 0, m_fieldAt = 0, m_fieldPass = 0; bool m_fieldNew = false, m_fieldSoft = false; u32 m_fieldHard = 0, m_boost = 0; bool m_maybeSame = false, m_same = false, m_known1 = false; /* its light lies in a file */ /* the scene that was there before, loaded once more: its light is known */ f64 m_realLast = 0; f32 m_went = 0; f32 m_boostLeft = 180; bool m_boostTired = false; void hurryUp() { if (!m_boostTired) m_boost = 60; } struct Around { f32 v[16] = {}; f32 differs(const Around& o) const; } m_around; /* sun and sky the light was worked out with */ f32 m_aroundWait = 0; float4 m_touchAll{}; vector<RenderScene::Kept> m_keptThings; vector<u8> m_loadPlaces, m_loadLight; u32 m_loadCount = 0, m_version = 0, m_saved = 0, m_savedLeft = 0, m_still = 0; float3 m_stillEye, m_stillLook; f32 m_idle = 0; struct Saving { rhi::Buffer place, light; bool sort = false; float3 eye; vector<u8> places, lights; u32 count = 0, version = 0; u64 at = 0; string path; Around around; vector<RenderScene::Kept> things; std::atomic<bool> done{false}; }; std::shared_ptr<Saving> m_saving; u32 m_fieldSave = 0; bool loadLight(); void saveLight(rhi::Cmd& c); void startSaving(rhi::Cmd& c, bool sort, const string& path); static void writeLight(Saving& s); bool worthSaving() const; Around around() const; u64 m_fieldOf = ~0ull; u32 m_fieldSlot = 0; vector<u32> m_fieldAgain; rhi::Buffer b_pieceKeys, b_piecePlace, b_pieceLight, b_pieceSeen, b_pieceList, b_pieceBeacons, b_pieceCount, b_pieceLive, b_pieceBase, b_liveSpots, b_liveAir, b_pieceInfo, b_pieceRead[rhi::kFrames]; u32 m_pieces = 0, m_pieceNew = 0, m_pieceElse = 0, m_pieceRest = 0, m_sinceSaved = 0, m_loaded = 0; u32 m_sortWait = 0; bool m_sorted = false;
    quat m_lastView; float3 m_eye; f32 m_step = 0; u32 m_young = 0, m_airYoung = 10000; bool m_airForgot = false; f32 m_learnMs = 2, m_roundCost = .0022f, m_airCost = .0045f, m_roundsDone = 0, m_airDone = 0; u32 m_planOf = 0, m_planPart = 0; rhi::Buffer b_answers, b_singles; f32 m_fillTime = 0, m_sinceNew = 9; u64 m_generation = 0; u32 m_settle = 0, m_lightReady = 0, m_pieceGoal = 0, m_pieceShown = 0, m_pieceAgain = 0, m_pieceBase = 0; bool m_base = false, m_learning = false, m_wasLive = false; u32 m_liveTurn = 0; bool m_hold = false, m_reset = true, m_hzbValid = false, m_cacheCleared = false, m_filling = false, m_rrActive = false, m_dlssActive = false, m_fsrActive = false, m_wasReference = false, m_oldRtx = false; i32 m_upscaler = 0; u64 m_skyKey = 0; u32 m_frame = 0, m_lastFrame = 0, m_warm = 0, m_warmStep = 0, m_shown = 0, m_samples = 0, m_ping = 0; f32 m_exposure = 1, m_prevExposure = 1, m_adapted = -1, m_place = 0, m_daylight = 0; float4 m_knownSun{}; u64 m_refKey = 0; mat4 m_prevView; f32 m_jx = 0, m_jy = 0;
    u32 m_pickX = 0, m_pickY = 0, m_pickState = 0, m_pickSlot = 0; PickResult m_pick; bool m_histogramValid[rhi::kFrames] = {}; float3 m_skyIrradiance; TextureAsset* m_skyMap = nullptr;
};
} // namespace core
