// Core Engine - component reflection. Describes fields once; serialisation, the inspector and the remote API all use it.
//   struct Health { float value = 100; };
//   CORE_COMPONENT(Health, CORE_FIELD(value, Min(0)))          // in one .cpp file
#pragma once
#include "base/json.h"

namespace core {
class World; struct Entity;
enum class FieldType : u8 { Bool, Int, Float, Float2, Float3, Float4, Color, Quat, String, Enum, Asset, EntityRef, AssetList, Data /* any JSON */, Lines /* list of texts */ };
struct FieldInfo {
    const char* name; FieldType type; u32 offset; f32 minValue = -1e30f, maxValue = 1e30f, step = 0.01f;
    vector<const char*> options;     // enum names
    const char* assetKind = nullptr; // "model", "material", "texture", "audio"
    const char* tip = nullptr; bool hidden = false, state = false, alpha = false; // alpha: a colour with four numbers; state: written by the engine, shown by entity.get while playing
};
struct Collision { float3 point, normal; f32 impulse; };
struct ComponentType {
    string name; u32 size = 0, align = 0, id = 0; vector<FieldInfo> fields; bool game = false; // game: registered by the game module
    void (*construct)(void*) = nullptr; void (*destruct)(void*) = nullptr; void (*move)(void* dst, void* src) = nullptr; void (*copy)(void* dst, const void* src) = nullptr;
    // Optional behaviour callbacks, detected from member functions: start / update / fixedUpdate / onCollision / onEvent / stop
    void (*start)(void*, World&, Entity) = nullptr; void (*update)(void*, World&, Entity, f32) = nullptr; void (*fixedUpdate)(void*, World&, Entity, f32) = nullptr; void (*collision)(void*, World&, Entity, Entity, const Collision&) = nullptr; void (*stop)(void*, World&, Entity) = nullptr; void (*event)(void*, World&, Entity, const string&) = nullptr;
};
CORE_API u32 registerComponent(ComponentType&& t); // replaces a type of the same name (hot reload)
CORE_API void unregisterGameComponents();
CORE_API const ComponentType* componentType(u32 id);
CORE_API const ComponentType* findComponentType(string_view name);
CORE_API u32 componentTypeCount();
CORE_API void setRegisteringGame(bool on);
CORE_API Json fieldToJson(const FieldInfo& f, const void* component);
CORE_API u32 entityRefByName(const string& name); CORE_API string entityRefName(u32 id); // stands for an entity until World::byStableId looks the name up
CORE_API bool fieldFromJson(const FieldInfo& f, void* component, const Json& v);
CORE_API Json componentToJson(const ComponentType& t, const void* component, bool onlyChanged = true, bool withState = true); // onlyChanged: skips default values
CORE_API void componentFromJson(const ComponentType& t, void* component, const Json& v);

struct Min { f32 v; }; struct Max { f32 v; }; struct Range { f32 a, b; }; struct Step { f32 v; }; struct AsColor {}; struct AssetKind { const char* kind; }; struct Tip { const char* text; }; struct Hidden {}; struct State {}; struct Options { std::initializer_list<const char*> names; };
struct AssetRef { string path; AssetRef() = default; AssetRef(string p) : path(std::move(p)) {} AssetRef(const char* p) : path(p) {} bool operator==(const AssetRef&) const = default; };

namespace detail {
template <class T> constexpr FieldType fieldTypeOf();
CORE_API u32 typeIdByName(const char* name);
template <class T> struct TypeName;
inline void apply(FieldInfo& f, Min m) { f.minValue = m.v; } inline void apply(FieldInfo& f, Max m) { f.maxValue = m.v; } inline void apply(FieldInfo& f, Range r) { f.minValue = r.a; f.maxValue = r.b; } inline void apply(FieldInfo& f, Step s) { f.step = s.v; } inline void apply(FieldInfo& f, AsColor) { f.alpha = f.type == FieldType::Float4; f.type = FieldType::Color; } inline void apply(FieldInfo& f, AssetKind k) { f.assetKind = k.kind; } inline void apply(FieldInfo& f, Tip t) { f.tip = t.text; } inline void apply(FieldInfo& f, Hidden) { f.hidden = true; } inline void apply(FieldInfo& f, State) { f.hidden = f.state = true; } inline void apply(FieldInfo& f, Options o) { f.type = FieldType::Enum; f.options = o.names; }
template <class T> FieldInfo makeField(const char* name, size_t offset) {
    FieldInfo f{name, FieldType::Float, u32(offset)}; using U = std::remove_cv_t<T>;
    if constexpr (std::is_same_v<U, bool>) f.type = FieldType::Bool; else if constexpr (std::is_same_v<U, i32> || std::is_same_v<U, u32>) f.type = FieldType::Int; else if constexpr (std::is_same_v<U, f32>) f.type = FieldType::Float; else if constexpr (std::is_same_v<U, float2>) f.type = FieldType::Float2; else if constexpr (std::is_same_v<U, float3>) f.type = FieldType::Float3; else if constexpr (std::is_same_v<U, float4>) f.type = FieldType::Float4; else if constexpr (std::is_same_v<U, quat>) f.type = FieldType::Quat; else if constexpr (std::is_same_v<U, string>) f.type = FieldType::String; else if constexpr (std::is_same_v<U, AssetRef>) f.type = FieldType::Asset; else if constexpr (std::is_same_v<U, vector<AssetRef>>) f.type = FieldType::AssetList; else if constexpr (std::is_same_v<U, Entity>) f.type = FieldType::EntityRef; else if constexpr (std::is_same_v<U, Json>) f.type = FieldType::Data; else if constexpr (std::is_same_v<U, vector<string>>) f.type = FieldType::Lines; else static_assert(sizeof(T) == 0, "unsupported field type");
    return f;
}
template <class T, class... O> FieldInfo field(const char* name, size_t offset, O... o) { FieldInfo f = makeField<T>(name, offset); (apply(f, o), ...); return f; }
template <class T> ComponentType describe(const char* name, std::initializer_list<FieldInfo> fields) {
    ComponentType t; t.name = name; t.size = sizeof(T); t.align = alignof(T); t.fields = fields;
    t.construct = [](void* p) { new (p) T(); }; t.destruct = [](void* p) { static_cast<T*>(p)->~T(); }; t.move = [](void* d, void* s) { new (d) T(std::move(*static_cast<T*>(s))); }; t.copy = [](void* d, const void* s) { *static_cast<T*>(d) = *static_cast<const T*>(s); };
    if constexpr (requires(T& x, World& w, Entity e) { x.start(w, e); }) t.start = [](void* p, World& w, Entity e) { static_cast<T*>(p)->start(w, e); };
    if constexpr (requires(T& x, World& w, Entity e, f32 d) { x.update(w, e, d); }) t.update = [](void* p, World& w, Entity e, f32 d) { static_cast<T*>(p)->update(w, e, d); };
    if constexpr (requires(T& x, World& w, Entity e, f32 d) { x.fixedUpdate(w, e, d); }) t.fixedUpdate = [](void* p, World& w, Entity e, f32 d) { static_cast<T*>(p)->fixedUpdate(w, e, d); };
    if constexpr (requires(T& x, World& w, Entity e, const Collision& c) { x.onCollision(w, e, e, c); }) t.collision = [](void* p, World& w, Entity e, Entity o, const Collision& c) { static_cast<T*>(p)->onCollision(w, e, o, c); };
    if constexpr (requires(T& x, World& w, Entity e, const string& s) { x.onEvent(w, e, s); }) t.event = [](void* p, World& w, Entity e, const string& s) { static_cast<T*>(p)->onEvent(w, e, s); };
    if constexpr (requires(T& x, World& w, Entity e) { x.stop(w, e); }) t.stop = [](void* p, World& w, Entity e) { static_cast<T*>(p)->stop(w, e); };
    return t;
}
struct Registrar { Registrar(void (*fn)()); };
CORE_API void addStaticRegistration(void (*fn)());
inline Registrar::Registrar(void (*fn)()) { addStaticRegistration(fn); }
} // namespace detail
CORE_API void runStaticRegistrations();

// Component ids are looked up by name once per module, so engine and game DLLs agree on them
template <class T> struct ComponentId { static inline u32 value = ~0u; };
template <class T> u32 componentId() { u32& v = ComponentId<T>::value; if (v == ~0u) v = detail::typeIdByName(detail::TypeName<T>::get()); return v; }

#define CORE_FIELD(member, ...) ::core::detail::field<decltype(CoreSelf::member)>(#member, offsetof(CoreSelf, member), ##__VA_ARGS__)
// Put after the struct definition when other files use the component
#define CORE_DECLARE_COMPONENT(T) template <> struct core::detail::TypeName<T> { static const char* get() { return #T; } };
#define CORE_REGISTER_COMPONENT(T, ...) static ::core::detail::Registrar CORE_CAT(_reg_, __LINE__)([] { using CoreSelf = T; __pragma(warning(suppress : 4116)) ::core::registerComponent(::core::detail::describe<T>(#T, {__VA_ARGS__})); });
#define CORE_COMPONENT(T, ...) CORE_DECLARE_COMPONENT(T) CORE_REGISTER_COMPONENT(T, __VA_ARGS__)
} // namespace core
