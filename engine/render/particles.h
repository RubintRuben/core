// Core Engine - GPU particle system for the ParticleEmitter component. Costs nothing while no emitter is alive.
#pragma once
#include "render/gpu_table.h"
#include "render/scene.h"

namespace core {
class Particles : NoCopy {
public:
    static constexpr u32 kMax = 1u << 18, kEmitters = 1024; // particles, emitters
    static void registerPipelines(); Particles(); ~Particles();
    void clear(); // forgets everything, bursts start again
    void update(World& w, f32 dt); bool active() const { return !m_gpu.empty(); } u32 alive() const { return m_alive; }
    void simulate(rhi::Cmd& c, bool fast); // needs the frame constants, the TLAS and the radiance cache in UAV state
    void draw(rhi::Cmd& c, rhi::Texture& color, rhi::Texture& mask, rhi::Texture& depth, rhi::Texture& viewDepth);
private:
    struct State { u32 entity = 0, first = 0, capacity = 0, cursor = 0; f32 carry = 0, age = 0, recent = 0, orphan = 0; bool fresh = true, seen = false, started = false; float3 position; gpu::Emitter gpu{}; };
    bool reserve(State& s, u32 n); void pushGpu(State& s, f32 dt);
    vector<State> m_states; vector<gpu::Emitter> m_gpu; vector<gpu::uint2> m_chunks; RangeAllocator m_ranges; World* m_world = nullptr; u32 m_alive = 0, m_seed = 1; bool m_warned = false, m_readValid[rhi::kFrames] = {};
    rhi::Buffer b_particles, b_list, b_sorted, b_counters, b_emitters, b_chunks, b_read[rhi::kFrames];
};
} // namespace core
