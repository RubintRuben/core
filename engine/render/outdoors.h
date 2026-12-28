// Core Engine - what the light needs when no rays are traced (shadow atlas), clouds and rain.
#pragma once
#include "render/scene.h"

namespace core {
class Shadows : NoCopy { // sun cascades, two maps from above and up to four lamps in one atlas; far views are drawn less often
public:
    static void registerPipelines(); ~Shadows(); rhi::Texture& glow() { return t_glow; }
    struct Work { rhi::Buffer &counters, &args, &chunks, &visible; };
    void update(const float3& eye, const float3& forward, const float3& sun, span<const gpu::Light> lights, bool sunOn, bool lamps, bool above, bool open, i32 quality, bool all); // before the frame constants
    void fill(gpu::FrameConstants& f) const; void render(rhi::Cmd& c, const Work& w, u32 instances);
private:
    static constexpr u32 kSky = 6 + 24, kViews = kSky + 1; gpu::ShadowView m_views[kViews] = {}; float3 m_at[kViews], m_lamp[4]; u32 m_light[4] = {~0u, ~0u, ~0u, ~0u}; bool m_used[4] = {}; vector<u32> m_due; float3 m_sun; u32 m_frame = 0, m_size = 0; bool m_on = false, m_above = false;
    rhi::Texture t_atlas, t_sky, t_open, t_openAge, t_glow; rhi::Buffer b_views; gpu::int4 m_cells{}, m_cellsBefore{}; bool m_open = false, m_openFresh = true; u32 m_skyAt = 0, m_skyDone = 0, m_seen = 0, m_calm = 0; float3 m_eye;
    void skyView(u32 i); void draw(rhi::Cmd& c, const Work& w, u32 instances, span<const u32> due, rhi::Texture& to);
    void ortho(u32 id, const float3& centre, const float3& x, const float3& y, const float3& z, f32 radius, f32 depth, f32 smallest);
};
class Weather : NoCopy {
public:
    static void registerPipelines(); ~Weather();
    void update(const Environment& env, f32 dt, bool cut); void fill(gpu::FrameConstants& f) const; f32 sun() const { return m_sun; } f32 wet() const { return m_wet; }
    void clouds(rhi::Cmd& c); // needs the sky
    void light(rhi::Cmd& c); // the sky as 9 coefficients, for the mode without rays
    void rain(rhi::Cmd& c, rhi::Texture& picture, rhi::Texture& depth, rhi::Texture& normal);
private:
    f32 m_rain = 0, m_wet = 0, m_cover = 0, m_sun = 1, m_wind = 1, m_blown = 0, m_drawnCover = -1; float2 m_dir{.8f, .6f}, m_drift; f32 m_time = 0; u32 m_phase = 0; bool m_whole = true, m_ready = false; float3 m_drawnSun, m_sunDir; rhi::Texture t_noise, t_clouds; rhi::Buffer b_sh; bool m_baked = false; friend class Renderer;
};
} // namespace core
