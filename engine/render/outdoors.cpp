#include "render/outdoors.h"

namespace core {
using rhi::Cmd; using rhi::GpuScope; static constexpr auto SRV = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE; static constexpr auto UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; static u32 groups(u32 n, u32 g = 8) { return (n + g - 1) / g; }
static rhi::Pipeline *s_reset, *s_instances, *s_prepare, *s_meshlets, *s_order, *s_sort, *s_draws, *s_open, *s_solid, *s_masked, *s_bake, *s_clouds, *s_down, *s_sh, *s_rain;
namespace { struct Tile { f32 x, y, w; }; constexpr Tile kTiles[6] = {{0, 0, .5f}, {.5f, 0, .5f}, {0, .5f, .5f}, {.5f, .5f, .25f}, {.75f, .5f, .25f}, {.5f, .75f, .125f}}; // the lamps fill 6 x 4 tiles of a sixteenth beside the last one
Tile tile(u32 id) { return id == 30 ? Tile{0, 0, 1} : id < 6 ? kTiles[id] : Tile{.625f + f32((id - 6) % 6) / 16, .75f + f32((id - 6) / 6) / 16, 1 / 16.f}; } }

void Shadows::registerPipelines() {
    auto p = [](const char* e) { return rhi::computePipeline("passes/shadow.hlsl", e); }; s_reset = p("reset"); s_instances = p("instances"); s_prepare = p("prepare"); s_meshlets = p("meshlets"); s_order = p("order"); s_sort = p("sort"); s_draws = p("draws"); s_open = rhi::computePipeline("passes/skyopen.hlsl");
    rhi::MeshPipelineDesc d; d.file = "passes/shadow.hlsl"; d.dsv = DXGI_FORMAT_D32_FLOAT; d.cull = D3D12_CULL_MODE_NONE; s_solid = rhi::graphicsPipeline(d); d.defines = {"MASKED"}; d.ps = "psMain"; s_masked = rhi::graphicsPipeline(d);
}
Shadows::~Shadows() { rhi::destroy(t_atlas); for (rhi::Texture* t : {&t_sky, &t_open, &t_openAge, &t_glow}) rhi::destroy(*t); rhi::destroy(b_views); }
void Shadows::ortho(u32 id, const float3& c, const float3& x, const float3& y, const float3& z, f32 r, f32 depth, f32 smallest) { // looks along -z; 1 at the side of the light
    gpu::ShadowView& v = m_views[id]; const Tile t = tile(id); const f32 texel = 2 * r / (id == kSky ? 1024.f : t.w * f32(m_size)), cx = std::floor(dot(c, x) / texel) * texel, cy = std::floor(dot(c, y) / texel) * texel, cz = dot(c, z); // whole texels, so that edges do not crawl when the camera moves
    v.clip.r[0] = float4(x * (1 / r), -cx / r); v.clip.r[1] = float4(y * (1 / r), -cy / r); v.clip.r[2] = float4(z * (1 / depth), .5f - cz / depth); v.clip.r[3] = {0, 0, 0, 1}; v.rect = {t.w, t.w, t.x, t.y}; v.info = {texel, depth, smallest, .5f / r}; v.origin = {id < 2 ? cz + r * (id ? 1.1f : .9f) : 1e9f, cz - depth * .5f, 0, 0}; /* what is further towards the sun is left to the next, coarser map: its shadow is soft anyway, and crowns above each other were most of the work */ m_at[id] = c; if (id != kSky) m_due.push_back(id);
}
void Shadows::skyView(u32 i) { // 64 directions, spread evenly over the sky; ones that follow each other lie far apart
    u32 k = 0; for (u32 b = 0; b < 6; b++) k |= (i >> b & 1) << (5 - b); const f32 y = (f32(k) + .5f) / 64, s = std::sqrt(1 - y * y), a = f32(k) * 2.39996323f; const float3 z{s * std::cos(a), y, s * std::sin(a)}, x = normalize(cross(std::fabs(z.y) > .9f ? float3(1, 0, 0) : float3(0, 1, 0), z)); ortho(kSky, m_eye, x, cross(z, x), z, 30, 200, 1.5f);
}
void Shadows::update(const float3& eye, const float3& forward, const float3& sun, span<const gpu::Light> lights, bool sunOn, bool lamps, bool above, bool open, i32 quality, bool all) {
    m_due.clear(); m_on = sunOn || lamps || above; m_above = above; m_open = open && m_on; if (!m_open) m_openFresh = true; if (!m_on) return; m_frame++; const u32 size = quality <= 0 ? 2048 : quality == 1 ? 3072 : 4096;
    if (m_size != size) { rhi::destroy(t_atlas); t_atlas = rhi::createTexture({.width = size, .height = size, .format = DXGI_FORMAT_D32_FLOAT, .dsv = true, .name = "shadow atlas"}); m_size = size; all = true; for (auto& v : m_views) v = {}; } if (!b_views) b_views = rhi::createBuffer({.size = sizeof m_views, .stride = sizeof(gpu::ShadowView), .name = "shadow views"});
    if (m_open) {
        if (!t_open) { t_sky = rhi::createTexture({.width = 1024, .height = 1024, .format = DXGI_FORMAT_D32_FLOAT, .dsv = true, .name = "depth towards the sky"}); t_open = rhi::createTexture({.width = 64, .height = 32, .depth = 64, .format = DXGI_FORMAT_R16G16B16A16_FLOAT, .uav = true, .name = "open sky"}); t_glow = rhi::createTexture({.width = 64, .height = 32, .depth = 64, .format = DXGI_FORMAT_R16G16B16A16_FLOAT, .uav = true, .name = "light of the surroundings"}); t_openAge = rhi::createTexture({.width = 64, .height = 32, .depth = 64, .format = DXGI_FORMAT_R8_UINT, .uav = true, .name = "open sky, age"}); }
        if (all) m_openFresh = true; m_eye = eye; const float3 e = eye * (1 / .75f); m_cells = {i32(std::floor(e.x)) - 32, i32(std::floor(e.y)) - 14, i32(std::floor(e.z)) - 32, 1}; if (m_openFresh) m_skyDone = 0;
    }
    if (sunOn) {
        static const f32 kRadius[4] = {7, 24, 80, 260}, kSmall[4] = {1.5f, 2, 2.2f, 1.5f}; static const u32 kEvery[4] = {1, 2, 4, 16}, kWhen[4] = {0, 1, 2, 4}; const float3 z = normalize(sun), x = normalize(std::fabs(z.y) > .99f ? float3(1, 0, 0) : cross(float3(0, 1, 0), z)), y = cross(z, x); const bool turned = dot(m_sun, z) < .99995f; if (turned) m_sun = z;
        for (u32 i = 0; i < 4; i++) { const f32 r = kRadius[i]; const float3 c = eye + forward * (r * (i < 3 ? .7f : .4f)); if (all || m_views[i].info.x <= 0 || m_frame % kEvery[i] == kWhen[i] % kEvery[i] || lengthSq(c - m_at[i]) > r * r * .06f || (turned && i < 2)) ortho(i, c, x, y, z, r, 700, kSmall[i]); }
    } else for (u32 i = 0; i < 4; i++) m_views[i].info.x = 0;
    if (above) for (u32 i = 4; i < 6; i++) if (all || m_views[i].info.x <= 0 || m_frame % 16 == (i == 4 ? 6 : 14) || lengthSq(eye - m_at[i]) > 36) ortho(i, eye, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}, 42, 160, i == 4 ? .6f : 1.5f);
    if (!lamps) { for (u32& l : m_light) l = ~0u; for (bool& u : m_used) u = false; return; }
    struct Near { f32 score; u32 light; }; static vector<Near> v; v.clear(); auto at = [&](u32 i) { return float3(lights[i].px, lights[i].py, lights[i].pz); }; for (u32 i = 0; i < lights.size(); i++) if (lights[i].type != LIGHT_MESH) { const f32 d = max(length(at(i) - eye) - lights[i].range, 0.f); if (d < 60) v.push_back({lights[i].power / (lengthSq(at(i) - eye) + 4), i}); } std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.score > b.score; }); if (v.size() > 4) v.resize(4);
    bool taken[4] = {}, due[4] = {}; vector<u32> fresh; for (auto& n : v) { bool found = false; for (u32 s = 0; s < 4 && !found; s++) if (m_used[s] && !taken[s] && lengthSq(m_lamp[s] - at(n.light)) < .0004f) { taken[s] = found = true; m_light[s] = n.light; } if (!found) fresh.push_back(n.light); }
    for (u32 l : fresh) for (u32 s = 0; s < 4; s++) if (!taken[s]) { taken[s] = due[s] = m_used[s] = true; m_light[s] = l; m_lamp[s] = at(l); break; }
    for (u32 s = 0; s < 4; s++) { if (!taken[s]) { m_used[s] = false; m_light[s] = ~0u; continue; } if (!all && !due[s] && m_frame % 8 != s * 2 + 1) continue; const float3 o = at(m_light[s]), f[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}; const f32 zn = max(lights[m_light[s]].radius * 1.2f, .06f); // a bulb does not stand in its own light
        for (u32 k = 0; k < 6; k++) { const u32 id = 6 + s * 6 + k; gpu::ShadowView& q = m_views[id]; const Tile t = tile(id); const float3 u = std::fabs(f[k].y) > .5f ? float3(0, 0, 1) : float3(0, 1, 0), x = cross(u, f[k]); q.clip.r[0] = float4(x, -dot(x, o)); q.clip.r[1] = float4(u, -dot(u, o)); q.clip.r[2] = {0, 0, 0, zn}; q.clip.r[3] = float4(f[k], -dot(f[k], o)); q.rect = {t.w, t.w, t.x, t.y}; q.info = {2 / (t.w * f32(m_size)), 0, zn, 1}; q.origin = float4(o, lights[m_light[s]].range); m_due.push_back(id); } }
}
void Shadows::fill(gpu::FrameConstants& f) const { f.shadowMap = m_on ? t_atlas.srv : NO_INDEX; f.shadowViews = m_on ? b_views.srv : NO_INDEX; f.lampShadows = {m_light[0], m_light[1], m_light[2], m_light[3]}; f.openCells = {m_cells.x, m_cells.y, m_cells.z, m_open ? 1 : 0}; f.openMap = t_open.srv; f.openAge = t_openAge.srv; f.glowMap = t_glow.srv; f.glowOut = t_open ? t_glow.uav[0] : 0; }
void Shadows::render(Cmd& c, const Work& w, u32 instances) {
    if (!m_on) return; auto views = [&] { c.transition(b_views, D3D12_RESOURCE_STATE_COPY_DEST); c.upload(b_views, 0, m_views, sizeof m_views); c.transition(b_views, SRV); };
    const bool moved = m_cells.x != m_cellsBefore.x || m_cells.y != m_cellsBefore.y || m_cells.z != m_cellsBefore.z; m_calm = moved ? 0 : m_calm + 1; if (m_open && (moved || m_openFresh || m_skyDone < 400 || m_seen != instances || m_calm % (m_calm > 240 ? 4 : 2) == 0)) { GpuScope t(c, "Open sky"); if (m_seen != instances && m_skyDone < 400) { m_openFresh = true; m_skyDone = 0; } m_seen = instances; /* a scene that is still loading */ c.transition(t_open, UAV); c.transition(t_openAge, UAV); c.transition(t_glow, UAV); const u32 id = kSky; // a new place gets several directions at once
        for (u32 i = 0, n = m_skyDone < 64 ? 64 : m_skyDone < 400 ? 4 : 1; i < n; i++) { skyView(m_skyAt++ & 63); m_skyDone++; views(); draw(c, w, instances, {&id, 1}, t_sky); c.transition(t_sky, SRV); struct { u32 depth, view, open, age; gpu::int4 cells, before; } p{t_sky.srv, kSky, t_open.uav[0], t_openAge.uav[0], m_cells, m_cellsBefore}; p.cells.w = m_openFresh; c.compute(s_open, p, 16, 8, 16); c.uav(t_open.res.Get()); c.uav(t_openAge.res.Get()); m_openFresh = false; m_cellsBefore = m_cells; }
        c.transition(t_open, SRV); c.transition(t_openAge, SRV); c.transition(t_glow, SRV); }
    GpuScope t(c, "Shadow maps"); views(); draw(c, w, instances, m_due, t_atlas); c.transition(t_atlas, SRV);
}
void Shadows::draw(Cmd& c, const Work& w, u32 instances, span<const u32> due, rhi::Texture& to) {
    for (size_t from = 0; from < due.size(); from += 16) {
        const u32 n = u32(min<size_t>(due.size() - from, 16)); struct { u32 counters, args, chunks, visible, draw, views, pad[2], ids[4]; } p{w.counters.uav, w.args.uav, w.chunks.uav, w.visible.uav, 0, n, {}, {}}; D3D12_VIEWPORT vp[16]; D3D12_RECT rc[16]; for (u32 i = 0; i < n; i++) { const u32 id = due[from + i]; p.ids[i / 4] |= id << (i % 4 * 8); const Tile q = tile(id); const f32 s = f32(to.width); vp[i] = {q.x * s, q.y * s, q.w * s, q.w * s, 0, 1}; rc[i] = {LONG(q.x * s), LONG(q.y * s), LONG((q.x + q.w) * s), LONG((q.y + q.w) * s)}; }
        auto uavs = [&] { for (rhi::Buffer* b : {&w.counters, &w.args, &w.chunks, &w.visible}) { c.transition(*b, UAV); c.uav(b->res.Get()); } }; uavs(); c.compute(s_reset, p, 1, 1); uavs(); c.compute(s_instances, p, groups(instances, 64), 1); uavs(); c.compute(s_prepare, p, 1, 1); c.uav(); c.computeIndirect(s_meshlets, p, w.args, 0); uavs(); c.compute(s_order, p, 1, 1); uavs(); c.computeIndirect(s_sort, p, w.args, 12); uavs(); c.compute(s_draws, p, 1, 1);
        p.counters = w.counters.srv; p.visible = w.visible.srv; c.transition(w.counters, SRV); c.transition(w.visible, SRV); c.transition(w.args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT); c.beginRender({}, &to); c.clearDepth(to, rc, n); c.list->RSSetViewports(n, vp); c.list->RSSetScissorRects(n, rc);
        for (u32 b = 0; b < 2; b++) { p.draw = b; c.graphics(b ? s_masked : s_solid, &p, sizeof p); c.meshIndirect(w.args, 24 + b * 12); }
    }
}

// ---- clouds, wind and rain ----
void Weather::registerPipelines() { s_bake = rhi::computePipeline("passes/clouds.hlsl", "bake"); s_clouds = rhi::computePipeline("passes/clouds.hlsl", "render"); s_down = rhi::computePipeline("passes/clouds.hlsl", "down"); s_sh = rhi::computePipeline("passes/fast.hlsl", "sh"); s_rain = rhi::computePipeline("passes/rain.hlsl"); }
Weather::~Weather() { rhi::destroy(t_noise); rhi::destroy(t_clouds); rhi::destroy(b_sh); }
void Weather::update(const Environment& e, f32 dt, bool cut) {
    m_rain = saturate(e.rain); m_cover = saturate(max(e.clouds, m_rain * .9f)); m_wind = clamp(e.wind, 0.f, 6.f); const f32 a = radians(e.windDirection); m_dir = {std::sin(a), -std::cos(a)}; m_time += dt; m_blown += dt * (.35f + .65f * m_wind); m_drift += m_dir * (dt * .009f * (.4f + m_wind));
    const f32 want = max(saturate(e.wetness), saturate(m_rain * 4)); m_wet = cut ? want : want > m_wet ? min(want, m_wet + dt * (.03f + .12f * m_rain)) : max(want, m_wet - dt * .012f); // the ground gets wet in seconds and dries in a minute or two
    auto step = [](f32 a, f32 b, f32 x) { x = saturate((x - a) / (b - a)); return x * x * (3 - 2 * x); }; const f32 t = m_drift.x * 9 + m_drift.y * 5, pass = step(.1f, .5f, std::sin(t) * .5f + std::sin(t * 2.3f + 1) * .3f + std::sin(t * .37f + 2) * .3f - .35f + m_cover * .55f); m_sun = lerp(1.f, .012f, step(.5f, .9f, m_cover)) * lerp(1.f, .3f, pass * step(.15f, .4f, m_cover)); // now and then a cloud passes in front of the sun
    if (cut || std::fabs(m_cover - m_drawnCover) > .04f) m_whole = true;
}
void Weather::fill(gpu::FrameConstants& f) const { f.weather = {m_rain, m_wet, m_cover, m_sun}; f.wind = {m_dir.x, m_dir.y, m_wind, m_blown}; f.cloudMap = m_cover > .01f && t_clouds ? t_clouds.srv : NO_INDEX; f.skySh = b_sh ? b_sh.srv : NO_INDEX; }
void Weather::clouds(Cmd& c) {
    if (m_cover <= .01f || !t_clouds) return; GpuScope t(c, "Clouds"); constexpr u32 N = 128; struct { u32 output, noise, size, phase; float2 drift; f32 cover, whole; u32 source; } p{0, 0, N, 0, m_drift, m_cover, 0.f, 0};
    if (!m_baked) { m_baked = true; p.output = t_noise.uav[0]; c.transition(t_noise, UAV); c.compute(s_bake, p, N / 4, N / 4, N / 4); c.transition(t_noise, SRV); }
    if (dot(m_sunDir, m_drawnSun) < .9998f) m_whole = true; const bool whole = std::exchange(m_whole, false); p.output = t_clouds.uav[0]; p.noise = t_noise.srv; p.size = t_clouds.width; p.phase = (m_phase++ * 7) & 15; p.whole = whole ? 1.f : 0.f; c.transition(t_clouds, UAV, 0); const u32 g = groups(whole ? p.size : p.size / 4); c.compute(s_clouds, p, g, g); c.transition(t_clouds, SRV, 0); if (whole) { m_drawnCover = m_cover; m_drawnSun = m_sunDir; }
    if (whole || !(m_phase & 15)) for (u32 m = 1; m < t_clouds.mips; m++) { p.source = t_clouds.mipSrv[m - 1]; p.output = t_clouds.uav[m]; p.size = t_clouds.width >> m; c.transition(t_clouds, UAV, m); c.compute(s_down, p, groups(p.size), groups(p.size)); c.transition(t_clouds, SRV, m); }
}
void Weather::light(Cmd& c) { struct { u32 v[16]; } p{}; p.v[4] = b_sh.uav; c.transition(b_sh, UAV); c.compute(s_sh, p, 1, 1); c.transition(b_sh, SRV); }
void Weather::rain(Cmd& c, rhi::Texture& picture, rhi::Texture& depth, rhi::Texture& normal) {
    if (m_rain <= 0) return; GpuScope t(c, "Rain"); struct { u32 picture, depth, normal; f32 time; } p{picture.uav[0], depth.srv, normal.srv, std::fmod(m_time, 3600.f)}; c.transition(picture, UAV); c.transition(depth, SRV); c.transition(normal, SRV); c.compute(s_rain, p, groups(picture.width), groups(picture.height)); c.uav(picture.res.Get());
}
} // namespace core
