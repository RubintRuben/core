// Core Engine - GPU scene: mirrors a World into bindless tables and keeps the ray tracing acceleration structures up to date.
#pragma once
#include "assets/assets.h"
#include "render/animation.h"
#include "scene/components.h"
#include "render/landscape.h"

namespace core {
struct SceneCamera { float3 position; f32 pixelAngle = 0.001f; f32 time = 0; float3 forward{0, 0, -1}; f32 halfAngle = 4; /* of a cone around the picture */ bool sees(float3 c, f32 r) const { const float3 v = c - position; const f32 d = length(v); return d < r * 1.5f + .5f || std::acos(clamp(dot(v, forward) / d, -1.f, 1.f)) - std::asin(min(r / d, 1.f)) < halfAngle; } }; // pixelAngle: radians covered by one output pixel, drives LOD selection
struct SceneStats { u32 instances = 0, lights = 0, blasBuilt = 0, blasQueued = 0, skinned = 0; u64 triangles = 0, blasBytes = 0; };

class CORE_API RenderScene : NoCopy {
public:
    RenderScene(); ~RenderScene();
    void setWorld(World* w);                    // full resync
    void update(const SceneCamera& cam, f32 dt, bool animate);    // CPU side: mirrors world changes, picks LODs, samples animations
    void upload(rhi::Cmd& c);                   // tables, BLAS builds and compaction
    void buildDynamic(rhi::Cmd& c);             // needs bound frame constants: skinning, refits, TLAS
    void fill(gpu::FrameConstants& f) const;

    bool selected() const { return !m_selected.empty(); } void select(span<const Entity> e);          // outline flags
    AABB bounds(Entity e);                      // world space, with children; invalid when nothing is rendered
    bool nodeMatrix(Entity e, string_view node, mat4& world); // animated node or bone, for attachments
    bool changed() const { return m_changed; }  // anything visible changed in the last update (resets the reference path tracer)
    AABB houses(World& w) const; // around everything that is built: no plants, no ground
    bool takeTouched(float4& s) { if (m_touched.empty()) return false; s = m_touched.front(); m_touched.erase(m_touched.begin()); return true; } // where light that is kept has to be worked out again
    u32 liveLamps(u32 out[4], float3 eye, f32* share = nullptr) const; u32 changes = 0; /* places whose light had to be worked out again so far */ bool settleLamps = false, paused = false; /* the time of the game stands still: nobody has come to rest because of that */ f32 dimLux = .5f; /* less than this cannot be seen beside the rest of the picture */ f32 learning = 1; /* how quickly the kept light follows just now, 1 = every piece in every other picture */ // the four that matter most of those that move or change
    bool ready() const { return m_queue.empty() && m_calm > .12f && m_treesCalm > .12f; } // nothing has been added for a while
    // Light that is kept (Renderer::stored) belongs to the things and lamps that stand still. Each has a key made of what it is and where; what appears or vanishes changes the light around it
    struct Kept { u64 key = 0; float4 at; }; // at.w: how far around it something changes
    vector<Kept> kept() const; void keep(bool on) { m_keeping = on; m_delta.clear(); } void keepInstead(const vector<Kept>& before); // the light belongs to these
    f32 different() const; // share of what is different by how far it reaches, 0 to 1
    bool another() const { return m_another; } void known() { m_another = false; } // another scene was opened, and nobody has decided yet whose light it gets: until then the differences are kept
    bool accelReady() const; u32 accelLeft() const;                    // every requested BLAS is built
    bool pose(Entity e, const ModelData*& m, Pose& out) const; // as last drawn
    void relight() { m_sinceStale = 0; m_stale = {0, 0, 0, 1e9f}; m_epoch = m_epoch % 255 + 1; } // all light is different from now on: the light cache learns anew
    bool takeRebuilt() { return std::exchange(m_rebuilt, false); } // a scene has just finished loading: nothing that was seen before counts
    void setRays(bool on); // off: no acceleration structures
    span<const gpu::Light> lights() const { return m_lights; } bool glass() const { return m_glass; } bool panes() const { return m_panes; }
    void trim();                                // forgets moving copies nobody uses; before assets::release
    Landscape& landscape() { return m_landscape; }
    const SceneStats& stats() const { return m_stats; }
    World* world() const { return m_world; }
private:
    struct Skin { rhi::Buffer buffer; AccelBlock blas; u32 mesh = 0, geometry = 0, geometryCount = 0, vertexCount = 0; u32 boneOffset = 0; u32 updates = 0; bool deform = false; /* moved by a project shader instead of bones */ bool dirty = true, built = false, fresh = true, stale = true, rebuild = false, settle = false, asleep = false, copied = true; u8 period = 1; /* frames between two refits for the rays */ /* settle: one extra pass after motion stops so that the motion vectors return to zero */ u64 scratch = 0, scratchUpdate = 0; };
    struct Inst { bool see = false; /* glass or water */ Entity entity; ModelAsset* model = nullptr; u32 part = 0, mesh = 0, next = ~0u, table = ~0u, tableCount = 0; u8 lod = 0xFF; bool moved = false; Kept kept; float4 keptWorld[3]; u32 counted = 0; f32 held = 0, live = 0; /* seconds for which it still counts as held in the hand, as moving */ float3 center, offset; f32 radius = 0; bool hidden = false; u8 sharing = 0xFF; /* level and phase of the moving copy it shows */ u16 mover = 0xFFFF; u32 copyOf = ~0u; /* mover * 16 + level * 4 + phase */ std::unique_ptr<Skin> skin; };
    static constexpr u32 kCopyLods = 4; struct Copy { Skin* skin = nullptr; u32 users = 0; u64 wanted = 0; bool asked = false; }; struct Mover { ModelAsset* model = nullptr; vector<MaterialAsset*> over; u32 part = 0; Copy copy[kCopyLods][Landscape::kPhases]; }; vector<u32> m_copiesAsked; vector<Mover> m_movers; hash_map<string, u32> m_moverOf; vector<u32> m_slotCopy, m_slotsWaiting; /* copy that a plant of the landscape shows, plants whose copy is not ready yet */ u32 moverFor(ModelAsset* a, const vector<MaterialAsset*>& over, u32 part, bool always = false); // moving copies that all plants of a kind near the camera share
    struct PlantPart { ModelAsset* model = nullptr; u32 mesh = 0, table = ~0u, tableCount = 0; u16 mover = 0xFFFF; bool force = false; mat4 transform; };
    struct Pending { ModelAsset* model; u32 version, mesh, lod; };
    struct Compacting { ModelAsset* model; u32 version, mesh, lod, slot; };
    void addEntity(Entity e); u32 addModel(Entity e, ModelAsset* a, const vector<MaterialAsset*>& over, i32 part, u32 rayMask, bool hidden = false, float3 offset = {}, u32 lod = 0); void makeCopies(); Copy& copyOf(u32 id) { return m_movers[id >> 4].copy[id >> 2 & 3][id & 3]; } void addPlants(Entity e, Foliage& f); void updateLandscape(); void replaceChunk(ModelAsset* a); void writeSlot(u32 i); u32 total() const { return m_landscape.used() ? m_extBase + m_landscape.used() : u32(m_inst.size()); } void removeEntity(Entity e); void removeInstance(u32 i); void setTransform(u32 i, bool teleport); void rebuildLights(); void watchLights(f32 dt); void collectMeshLights(); void selectLod(u32 i, bool force); void requestBlas(ModelAsset* m, u32 mesh, u32 lod); void publishBlas(ModelAsset* m, u32 mesh, u32 rayLod);
    void createSkin(Inst& in, bool deform, u32 lod); void skinLod(Inst& in, u32 lod); u32 materialOf(const Inst& in, const ModelGeometry& g) const; void buildBlas(rhi::Cmd& c); void compact(rhi::Cmd& c); const mat4& partMatrix(const Inst& in, mat4& tmp);
    rhi::Buffer& scratch(rhi::Cmd& c, u64 size, u64& offset);

    World* m_world = nullptr; bool m_rays = true, m_glass = false, m_panes = false, m_resync = false, m_changed = true, m_tlasDirty = true, m_lightsDirty = true; SceneCamera m_cam; SceneStats m_stats; u32 m_lodCursor = 0, m_worldGeneration = 0; f32 m_deformTime = -1;
    vector<Inst> m_inst; vector<u32> m_head; vector<ModelAsset*> m_entityModel; GpuTable<gpu::Instance> m_gpu{"instances"}; GpuTable<u32> m_tables{"material overrides"}; vector<u32> m_movedLast, m_movedNow, m_held; void markHeld(f32 dt); vector<u32> m_live; u32 m_liveTick = 0; vector<float4> m_touched; void touch(float3 c, f32 r); struct Delta { i32 n = 0; float4 at; }; hash_map<u64, Delta> m_delta; bool m_keeping = false, m_keptDirty = true, m_another = false; f32 m_deltaWait = 0, m_lookWait = 0, m_treesCalm = 0, m_treesWait = 0; u32 m_look = 0, m_trees = 0; void count(const Kept& k, i32 n); void drop(Kept& k) { if (k.key) count(k, -1); k = {}; } u64 keyOf(u32 i) const; bool nudged(u32 i) const; void keepUp(f32 dt); struct Known; bool loose(const Known& k) const; /* a glowing thing on the move: a fireball, a monster that flashes white when it is hit. Nothing of it stays, so nothing is kept of it */ bool inHand(const Inst& in) const { return in.radius < .9f && distance(in.center, m_cam.position) < 1.7f; } vector<Entity> m_selected;
    vector<gpu::Light> m_lights; rhi::Buffer m_lightBuf, m_aliasBuf; f32 m_lightPower = 0; bool m_lightsUpload = false; struct Known { float3 p, d; f32 reach = 0, power = 0, wait = 0, heat = 0, calm = 0, fade = 0; u32 seen = 0, at = 0; bool live = false, loose = false; Kept kept; }; hash_map<u32, Known> m_known; vector<u32> m_lampKeys; vector<std::pair<u32, f32>> m_fading; u32 m_lampTick = 0, m_epoch = 1; f32 m_sinceStale = 9, m_bulk = 0, m_knownBulk = 0, m_bulkWait = 0, m_calm = 0; bool m_loading = true, m_rebuilt = false; bool m_lampsWait = false, m_lampsNew = false; f32 m_lampSpeed = 0; float4 m_moved{}, m_hold{}, m_stale{}; vector<gpu::Light> m_meshLights; u32 m_emissiveVersion = 0, m_flagsVersion = 0; bool m_meshLightsDirty = true, m_glow = true;
    vector<Pending> m_queue; vector<Compacting> m_compact[rhi::kFrames]; rhi::Buffer m_info, m_infoRead[rhi::kFrames];
    rhi::Buffer m_scratch; u64 m_scratchUsed = 0; rhi::Buffer m_tlas, m_tlasDesc; hash_map<u32, Pose> m_poses; vector<float4> m_bones; rhi::Buffer m_boneBuf; vector<u32> m_skinned; Landscape m_landscape; hash_map<u32, vector<vector<PlantPart>>> m_plants; u32 m_extBase = 0; vector<u32> m_slotsDirty;
};
} // namespace core
