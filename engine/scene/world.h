// Core Engine - entity component system. Sparse sets: components of one type are contiguous, iteration is cache friendly, add/remove is O(1).
#pragma once
#include "scene/reflect.h"

namespace core {
struct Entity { u32 id = 0; /* 20 bit index, 12 bit generation; 0 = none */ u32 index() const { return id & 0xFFFFF; } explicit operator bool() const { return id != 0; } bool operator==(const Entity&) const = default; };

struct Transform { // local to the parent
    float3 position; quat rotation; float3 scale{1, 1, 1};
};

class CORE_API World : NoCopy {
public:
    World(); ~World();
    // ---- entities ----
    Entity create(string_view name = "Entity", Entity parent = {});
    void destroy(Entity e); // with children; safe during iteration of update callbacks (deferred until the end of the update)
    bool valid(Entity e) const { return e.index() < m_gen.size() && e.id && m_gen[e.index()] == (e.id >> 20) && m_alive[e.index()]; }
    void clear();
    u32 count() const { return m_count; }
    const vector<Entity>& entities() const { return m_order; } // creation order, stable for the editor tree
    const string& name(Entity e) const; void setName(Entity e, string_view n);
    Entity find(string_view name) const; // first with that exact name

    // ---- hierarchy and transforms ----
    Entity parent(Entity e) const; void setParent(Entity e, Entity p, bool keepWorld = true); const vector<Entity>& children(Entity e) const;
    const Transform& local(Entity e) const; void setLocal(Entity e, const Transform& t);
    float3 position(Entity e); quat rotation(Entity e); // world space
    void setPosition(Entity e, float3 p); void setRotation(Entity e, quat q); void setScale(Entity e, float3 s); // world space position and rotation, local scale
    void translate(Entity e, float3 d) { Transform t = local(e); t.position += d; setLocal(e, t); }
    const mat4& matrix(Entity e); // world matrix, up to date
    bool visible(Entity e) const; void setVisible(Entity e, bool v);
    void updateTransforms(); // recomputes dirty matrices; the engine calls it every frame, any other time is fine too

    // ---- components ----
    void* addRaw(Entity e, u32 type); void* getRaw(Entity e, u32 type) const; void removeRaw(Entity e, u32 type);
    template <class T> T& add(Entity e, T v = {}) { T* p = static_cast<T*>(addRaw(e, componentId<T>())); *p = std::move(v); touch(e); return *p; }
    template <class T> T* get(Entity e) const { return static_cast<T*>(getRaw(e, componentId<T>())); }
    template <class T> bool has(Entity e) const { return get<T>(e) != nullptr; }
    template <class T> void remove(Entity e) { removeRaw(e, componentId<T>()); }
    void touch(Entity e); // call after editing a component the renderer or physics mirrors (MeshRenderer, Light, RigidBody, ...)

    template <class T> span<T> all() { Pool* p = pool(componentId<T>()); return p ? span<T>(reinterpret_cast<T*>(p->data), p->entities.size()) : span<T>(); }
    template <class T> span<const Entity> owners() { Pool* p = pool(componentId<T>()); return p ? span<const Entity>(p->entities) : span<const Entity>(); }
    // each<A, B>([](Entity e, A& a, B& b) { ... }) iterates every entity that has all listed components
    template <class T, class... Rest, class F> void each(F&& f) {
        Pool* p = pool(componentId<T>()); if (!p) return;
        for (u32 i = u32(p->entities.size()); i-- > 0;) { if (i >= p->entities.size()) continue; Entity e = p->entities[i]; T* a = reinterpret_cast<T*>(p->data) + i; if constexpr (sizeof...(Rest) == 0) f(e, *a); else { auto r = std::make_tuple(get<Rest>(e)...); if ((std::get<Rest*>(r) && ...)) f(e, *a, *std::get<Rest*>(r)...); } }
    }

    void eachComponent(const std::function<void(const ComponentType&, const void*, Entity)>& f) const { for (Pool* p : m_pools) if (p) for (size_t i = 0; i < p->entities.size(); i++) f(*p->info, p->data + i * p->info->size, p->entities[i]); }

    // ---- serialisation ----
    Json saveEntity(Entity e, bool withChildren = true) const; Entity loadEntity(const Json& j, Entity parent = {}, bool keepIds = false);
    void patchEntity(Entity e, const Json& j, bool exact = false); // applies name, transform, components; exact: also removes what the JSON does not mention
    Entity loadNode(const Json& j, Entity parent = {}, bool keepId = false); void linkNode(Entity e, const Json& j); // one entity without its children; the second finds the entities its components refer to, once all of them exist
    static constexpr u32 kPart = 0x40000000; // file ids of entities that belong to a loaded SubScene; the scene does not save them
    void setIdle(Entity e, bool on) { m_idle[e.index()] = on; } bool idle(Entity e) const { return m_idle[e.index()] != 0; } // idle: no game code, no moving bodies. The rest of its part is still loading
    void destroy(const vector<Entity>& es); u32 nextId() const { return m_nextStable; } void reserveIds(u32 next) { m_nextStable = max(m_nextStable, next); }
    bool restored = false; // true while the start functions run after a saved game was loaded: what they create is already there
    Json save() const; void load(const Json& j); bool saveFile(string_view path) const; bool loadFile(string_view path, string* error = nullptr);
    u32 stableId(Entity e) const; Entity byStableId(u32 id) const; // file ids, persistent across save and load
    void reportMissing(); // warns about references by name to entities that do not exist; they are connected as soon as an entity gets the name

    // ---- change tracking (renderer, physics, editor) ----
    vector<Entity> takeDirty();       // component or structure changes since the last call (renderer)
    vector<Entity> takePhysicsDirty(); // the same for physics, collected while playing
    vector<Entity> takeMoved() { return std::exchange(m_moved, {}); } // matrices that changed since the last call; for the renderer
    vector<Entity> takeShifted() { return std::exchange(m_shifted, {}); } // the same for physics, collected while playing
    u32 generation() const { return m_generation; } // bumps when another scene takes the place of this one
    u64 revision() const { return m_revision; } // bumps on every change

    // ---- simulation ----
    void runStart(); void runUpdate(f32 dt); void runFixedUpdate(f32 dt); void runStop(); void dispatchCollision(Entity a, Entity b, const Collision& c); void send(Entity e, const string& event); /* calls onEvent of its components; animations and cutscenes use it too */ bool playing() const { return m_playing; }
    Json settings = Json::object(); // scene wide settings: environment, post processing
private:
    struct Pool { u32 type; const ComponentType* info; u8* data = nullptr; u32 capacity = 0; vector<u32> sparse; vector<Entity> entities; };
    Pool* pool(u32 type) const { return type < m_pools.size() ? m_pools[type] : nullptr; }
    void destroyNow(Entity e); void markMoved(u32 index); void unlink(Entity e);
    vector<u16> m_gen; vector<u8> m_alive, m_visible, m_moveMark, m_dirtyMark, m_idle; void flushKill(); vector<u32> m_free, m_stable; vector<Entity> m_order; vector<string> m_names; vector<Transform> m_local; vector<mat4> m_world; vector<Entity> m_parent; vector<vector<Entity>> m_children; vector<Pool*> m_pools;
    vector<u32> m_moveQueue; vector<Entity> m_moved, m_shifted, m_dirty, m_physicsDirty, m_kill; hash_map<u32, u32> m_byStable; u32 m_count = 0, m_nextStable = 1, m_iterating = 0; u64 m_revision = 1; bool m_playing = false; struct Missing { Entity owner; u32 type; string field, name; bool told; }; vector<Missing> m_missing; Entity refer(u32 id, Entity owner, u32 type, const FieldInfo& f); void named(Entity e); vector<std::pair<Entity, u32>> m_pendingStart; u32 m_generation = 0;
};
template <> struct detail::TypeName<Transform> { static const char* get() { return "Transform"; } };
} // namespace core
