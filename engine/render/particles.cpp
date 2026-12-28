#include "render/particles.h"
#include "assets/assets.h"

namespace core {
using rhi::Cmd; static constexpr auto SRV = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE; static constexpr auto UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
static rhi::Pipeline *s_simulate, *s_simulateFast, *s_prefix, *s_scatter, *s_draw;
struct ParticlePush { u32 emitters, particles, chunks, list, counters, sorted, depth, alive; };
void Particles::registerPipelines() {
    s_simulate = rhi::computePipeline("passes/particles.hlsl", "simulate"); s_simulateFast = rhi::computePipeline("passes/particles.hlsl", "simulate", {"FAST"}); s_prefix = rhi::computePipeline("passes/particles.hlsl", "prefix"); s_scatter = rhi::computePipeline("passes/particles.hlsl", "scatter");
    rhi::MeshPipelineDesc d; d.file = "passes/particles.hlsl"; d.ps = "psMain"; d.rtv = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R8_UNORM}; d.dsv = DXGI_FORMAT_D32_FLOAT; d.cull = D3D12_CULL_MODE_NONE; d.depthWrite = false; d.blend = true; s_draw = rhi::graphicsPipeline(d);
}
Particles::Particles() { m_ranges.release(0, kMax); }
Particles::~Particles() { for (auto* b : {&b_particles, &b_list, &b_sorted, &b_counters, &b_emitters, &b_chunks}) rhi::destroy(*b); for (auto& b : b_read) rhi::destroy(b); }
void Particles::clear() { for (auto& s : m_states) m_ranges.release(s.first, s.capacity); m_states.clear(); m_gpu.clear(); m_chunks.clear(); m_alive = 0; }
bool Particles::reserve(State& s, u32 n) { // a larger ring; the old one lives on without an emitter until its particles are gone
    n = min(u32(alignUp<u64>(max(n, 64u), 64)), kMax); u64 at = m_ranges.alloc(n, 64); if (at == RangeAllocator::kNone) { if (!m_warned) CORE_WARN("more than %u particles, some emitters stay smaller", kMax); m_warned = true; return false; }
    if (s.capacity) { State old = s; old.entity = 0; old.orphan = max(old.gpu.lifeSpeed.y, .1f); m_states.push_back(old); } State& t = s; t.first = u32(at); t.capacity = n; t.cursor = 0; t.fresh = true; return true;
}
void Particles::pushGpu(State& s, f32 dt) { s.gpu.first = s.first; s.gpu.capacity = s.capacity; s.gpu.prevPosition.w = dt; s.gpu.flags = (s.gpu.flags & ~EMIT_RESET) | (s.fresh ? EMIT_RESET : 0); s.fresh = false; const u32 id = u32(m_gpu.size()); m_gpu.push_back(s.gpu); for (u32 i = 0; i < s.capacity; i += 64) m_chunks.push_back({id, s.first + i}); }
void Particles::update(World& w, f32 dt) {
    if (m_world != &w) { clear(); m_world = &w; } m_gpu.clear(); m_chunks.clear(); if (const u32* r = b_counters ? reinterpret_cast<const u32*>(b_read[rhi::frameSlot()].mapped) : nullptr; r && m_readValid[rhi::frameSlot()]) m_alive = *r; auto owners = w.owners<ParticleEmitter>(); if (owners.empty() && m_states.empty()) { m_alive = 0; return; }
    for (auto& s : m_states) s.seen = false; m_states.reserve(m_states.size() + owners.size() * 2);
    w.each<ParticleEmitter>([&](Entity e, ParticleEmitter& p) {
        size_t k = 0; while (k < m_states.size() && m_states[k].entity != e.id) k++; const mat4& m = w.matrix(e); const float3 at = m.position(); if (k == m_states.size()) { if (k >= kEmitters) return; State n; n.entity = e.id; n.position = at; m_states.push_back(n); } State* s = &m_states[k]; s->seen = true;
        const bool on = p.playing && w.visible(e); const f32 step = dt * max(p.timeScale, 0.f); u32 n = u32(max(p.pending, 0)); p.pending = 0; const f32 life = max(p.life.y, .01f); bool warm = false;
        if (on) { if (!s->started) { s->started = true; s->age = 0; n += u32(max(p.burst, 0)); warm = p.prewarm; } s->age += step; if (p.duration <= 0 || s->age <= p.duration) { s->carry += p.rate * step; const u32 whole = u32(s->carry); s->carry -= f32(whole); n += whole; } } else { s->started = false; s->carry = 0; }
        if (warm) n += u32(p.rate * (p.life.x + p.life.y) * .5f); s->recent = s->recent * std::exp(-step / life) + f32(n); const u32 need = p.max > 0 ? u32(p.max) : u32(max(on ? p.rate * life * 1.1f : 0.f, s->recent * 1.05f)) + 1;
        if (need > s->capacity && (n || s->capacity)) { const u32 want = p.max > 0 ? need : max(need, s->capacity * 3 / 2); reserve(*s, want); s = &m_states[k]; } if (!s->capacity) { s->position = at; return; } n = min(n, s->capacity);
        gpu::Emitter& g = s->gpu; const quat q = w.rotation(e); const f32 scale = length(m.column(1)), rad = kPi / 180; g.rotation = {q.x, q.y, q.z, q.w}; g.position = float4(at, scale); g.prevPosition = float4(s->position, step); s->position = at; g.shapeSize = float4(p.shapeSize, radians(clamp(p.spread, 0.f, 180.f)));
        g.color0 = float4(p.color, p.opacity); g.color1 = float4(p.midColor(), p.opacity); g.color2 = float4(p.endColor(), p.opacity); g.midpoint = p.midpoint; g.wind = float4(p.wind, 9.81f * p.gravity); g.lifeSpeed = {p.life.x, life, p.speed.x, p.speed.y}; g.sizes = {p.size.x, p.size.y, p.sizeEnd, p.stretch}; g.spin = {p.rotation.x * rad, p.rotation.y * rad, p.spin.x * rad, p.spin.y * rad};
        g.forces = {p.drag, p.turbulence, p.turbulenceScale, p.softness}; g.surface = {p.bounce, p.friction, p.emissive, p.additive}; g.fade = {p.fadeIn, p.fadeOut, p.frameRate, 0}; g.columns = u32(max(p.frames.x, 1.f)); g.rows = u32(max(p.frames.y, 1.f)); g.shape = u32(p.shape); g.seed = m_seed++;
        g.texture = NO_INDEX; if (!p.texture.path.empty()) { auto* t = assets::texture(p.texture.path, TextureUsage::Color); if (t->state == AssetState::Ready) g.texture = t->tex.srv; else if (t->state == AssetState::Loading) g.color0.w = g.color1.w = g.color2.w = 0; }
        g.flags = (p.collide || p.dieOnHit ? EMIT_COLLIDE : 0) | (p.dieOnHit ? EMIT_DIE_ON_HIT : 0) | (p.lit ? EMIT_LIT : 0) | (p.follow ? EMIT_FOLLOW : 0) | (warm ? EMIT_PREWARM : 0); g.spawnStart = s->cursor; g.spawnCount = n; s->cursor = (s->cursor + n) % s->capacity;
    });
    for (size_t i = 0; i < m_states.size();) { State& s = m_states[i]; if (s.entity && !s.seen) { s.entity = 0; s.orphan = s.gpu.lifeSpeed.y; } if (!s.entity) { s.gpu.spawnCount = 0; s.gpu.flags &= ~EMIT_FOLLOW; s.orphan -= dt; if (s.orphan <= 0 || !s.capacity) { m_ranges.release(s.first, s.capacity); m_states[i] = m_states.back(); m_states.pop_back(); continue; } }
        if (s.capacity && m_gpu.size() < kEmitters) pushGpu(s, s.entity ? s.gpu.prevPosition.w : dt); i++; }
}
void Particles::simulate(Cmd& c, bool fast) {
    if (!active()) return; if (!b_particles) {
        b_particles = rhi::createBuffer({.size = u64(kMax) * sizeof(gpu::Particle), .uav = true, .stride = sizeof(gpu::Particle), .name = "particles"}); b_list = rhi::createBuffer({.size = u64(kMax) * 8, .uav = true, .stride = 8, .name = "visible particles"}); b_sorted = rhi::createBuffer({.size = u64(kMax) * 8, .uav = true, .stride = 8, .name = "sorted particles"});
        b_counters = rhi::createBuffer({.size = 64 + 16384 * 4, .uav = true, .name = "particle counters"}); b_emitters = rhi::createBuffer({.size = kEmitters * sizeof(gpu::Emitter), .stride = sizeof(gpu::Emitter), .name = "particle emitters"}); b_chunks = rhi::createBuffer({.size = kMax / 64 * 8, .stride = 8, .name = "particle chunks"}); for (auto& b : b_read) b = rhi::createBuffer({.size = 16, .memory = rhi::Memory::Readback, .noViews = true, .name = "particle readback"});
    }
    c.upload(b_emitters, 0, m_gpu.data(), m_gpu.size() * sizeof(gpu::Emitter)); c.upload(b_chunks, 0, m_chunks.data(), m_chunks.size() * 8); c.transition(b_emitters, SRV); c.transition(b_chunks, SRV); c.clear(b_counters); for (auto* b : {&b_particles, &b_list, &b_sorted, &b_counters}) c.transition(*b, UAV); c.uav(b_counters.res.Get());
    ParticlePush p{b_emitters.srv, b_particles.uav, b_chunks.srv, b_list.uav, b_counters.uav, b_sorted.uav, 0, 0}; c.compute(fast ? s_simulateFast : s_simulate, p, u32(m_chunks.size()), 1); for (auto* b : {&b_particles, &b_list, &b_counters}) c.uav(b->res.Get()); c.compute(s_prefix, p, 1, 1); c.uav(b_counters.res.Get());
    c.compute(s_scatter, p, (min(u32(m_chunks.size()) * 64, kMax) + 63) / 64, 1); const u32 slot = rhi::frameSlot(); c.transition(b_counters, D3D12_RESOURCE_STATE_COPY_SOURCE); c.flush(); c.list->CopyBufferRegion(b_read[slot].res.Get(), 0, b_counters.res.Get(), 48, 4); m_readValid[slot] = true;
}
void Particles::draw(Cmd& c, rhi::Texture& color, rhi::Texture& mask, rhi::Texture& depth, rhi::Texture& viewDepth) {
    if (!active() || !b_particles) return; c.transition(b_particles, SRV); c.transition(b_sorted, SRV); c.transition(viewDepth, SRV); c.transition(b_counters, SRV | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT); c.beginRender({&color, &mask}, &depth);
    ParticlePush p{b_emitters.srv, b_particles.srv, 0, 0, b_counters.srv, b_sorted.srv, viewDepth.srv, 0}; c.graphics(s_draw, &p, sizeof p); c.list->ExecuteIndirect(rhi::meshSignature(), 1, b_counters.res.Get(), 32, nullptr, 0);
}
} // namespace core
