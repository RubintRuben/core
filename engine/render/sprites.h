// Core Engine - 2D scenes: Sprite, Tilemap, Light2D and Camera2D. Replaces the 3D passes completely while a Camera2D is active.
#pragma once
#include "assets/assets.h"
#include "scene/components.h"
#include "render/gpu_table.h"

namespace core {
CORE_API void advanceSprites(World& w, f32 dt); // SpriteAnimator
CORE_API void moveCameras2D(World& w, f32 dt, f32 aspect); // Camera2D following and staying in the level
CORE_API float2 spriteSize(const Sprite& s); // world units before the scale of the entity
CORE_API Entity camera2D(World& w); CORE_API Entity spriteAt(World& w, float2 p); // topmost
class Sprites : NoCopy {
public:
    static void registerPipelines(); ~Sprites(); void clear();
    struct Gpu { float2 pos, ax, ay, uv0, uv1; u32 color[2]; u32 tex, normal, flags; f32 emissive; u32 material; f32 pad; }; struct LightGpu { float2 pos; f32 radius, height; float3 color; f32 size; float2 dir; f32 cosIn, cosOut; u32 shadow; f32 depth; float2 pad; };
    void render(rhi::Cmd& c, World& w, float2 center, f32 height, f32 time, f32 particleDt, bool cut, rhi::Texture& out); // out: display size, gets linear colour
    u32 count() const { return u32(m_list.size()); } u32 particles() const { return m_alive; }
private:
    struct Key { u64 key; u32 index; }; struct Puff { float2 pos, vel; f32 age, life, size, angle, spin, seed; }; struct Emitter { vector<Puff> list; f32 carry = 0, age = 0; bool started = false, seen = false; float2 last; };
    void puffs(World& w, f32 dt); void collect(World& w, float2 lo, float2 hi, float2 center, bool ySort); void push(const Gpu& g, i32 order, f32 y); void sort();
    vector<Gpu> m_list, m_sorted; vector<Key> m_keys, m_swap; bool m_ySort = false; hash_map<u32, Emitter> m_emitters; u32 m_alive = 0, m_seed = 7, m_first = 0, m_lights = 0; rhi::Buffer b_sprites, b_lights, b_view; rhi::Texture t_lit, t_glow, t_normal, t_scene, t_sceneColor, t_jump[2], t_sdf, t_emission, t_cascade[2], t_gi[2]; float4 m_region; u32 m_ping = 0; bool m_giValid = false;
};
} // namespace core
