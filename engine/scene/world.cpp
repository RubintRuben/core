#include "scene/world.h"
#include "base/file.h"
#include "base/jobs.h"

namespace core {
static const string kNone; static const Transform kIdentity; static const vector<Entity> kNoChildren; static const mat4 kIdentityM;
World::World() { m_gen.push_back(0); m_alive.push_back(0); m_visible.push_back(0); m_moveMark.push_back(0); m_dirtyMark.push_back(0); m_idle.push_back(0); m_stable.push_back(0); m_names.emplace_back(); m_local.emplace_back(); m_world.emplace_back(); m_parent.emplace_back(); m_children.emplace_back(); }
World::~World() { clear(); for (Pool* p : m_pools) if (p) { _aligned_free(p->data); delete p; } }

Entity World::create(string_view name, Entity parent) {
    u32 i; if (!m_free.empty()) { i = m_free.back(); m_free.pop_back(); } else { i = u32(m_gen.size()); CORE_CHECK(i < 0xFFFFF, "too many entities"); m_gen.push_back(1); m_alive.push_back(0); m_visible.push_back(1); m_moveMark.push_back(0); m_dirtyMark.push_back(0); m_idle.push_back(0); m_stable.push_back(0); m_names.emplace_back(); m_local.emplace_back(); m_world.emplace_back(); m_parent.emplace_back(); m_children.emplace_back(); }
    while (m_byStable.count(m_nextStable)) m_nextStable++;
    Entity e{i | u32(m_gen[i]) << 20}; m_alive[i] = 1; m_visible[i] = 1; m_names[i] = name; m_local[i] = {}; m_world[i] = {}; m_parent[i] = {}; m_children[i].clear(); m_idle[i] = 0; m_stable[i] = m_nextStable++; m_byStable[m_stable[i]] = e.id; m_order.push_back(e); m_count++; m_revision++;
    if (valid(parent)) { m_parent[i] = parent; m_children[parent.index()].push_back(e); } markMoved(i); if (!m_missing.empty()) named(e); return e;
}
void World::unlink(Entity e) { Entity p = m_parent[e.index()]; if (valid(p)) std::erase(m_children[p.index()], e); m_parent[e.index()] = {}; }
void World::destroy(Entity e) { if (!valid(e)) return; if (m_iterating) { m_kill.push_back(e); return; } unlink(e); destroyNow(e); std::erase_if(m_order, [&](Entity x) { return !valid(x); }); }
void World::destroy(const vector<Entity>& es) { if (es.empty()) return; if (m_iterating) { m_kill.insert(m_kill.end(), es.begin(), es.end()); return; } for (Entity e : es) if (valid(e)) { unlink(e); destroyNow(e); } std::erase_if(m_order, [&](Entity x) { return !valid(x); }); }
void World::flushKill() { while (!m_iterating && !m_kill.empty()) destroy(std::exchange(m_kill, {})); }
void World::destroyNow(Entity e) {
    u32 i = e.index(); auto kids = std::move(m_children[i]); m_children[i].clear(); for (Entity c : kids) if (valid(c)) destroyNow(c);
    for (Pool* p : m_pools) if (p && i < p->sparse.size() && p->sparse[i] != ~0u) removeRaw(e, p->type);
    touch(e); m_byStable.erase(m_stable[i]); m_alive[i] = 0; m_gen[i] = u16((m_gen[i] + 1) & 0xFFF); if (!m_gen[i]) m_gen[i] = 1; m_free.push_back(i); m_count--; m_revision++;
}
void World::clear() { m_generation++; auto o = m_order; for (Entity e : o) if (valid(e)) { unlink(e); destroyNow(e); } m_order.clear(); m_nextStable = 1; m_moveQueue.clear(); std::fill(m_moveMark.begin(), m_moveMark.end(), u8(0)); m_moved.clear(); m_pendingStart.clear(); m_kill.clear(); settings = Json::object(); for (Pool* p : m_pools) if (p) { _aligned_free(p->data); p->data = nullptr; p->capacity = 0; p->sparse.clear(); p->entities.clear(); } }
const string& World::name(Entity e) const { return valid(e) ? m_names[e.index()] : kNone; }
void World::setName(Entity e, string_view n) { if (valid(e)) { m_names[e.index()] = n; m_revision++; if (!m_missing.empty()) named(e); } }
Entity World::find(string_view n) const { for (Entity e : m_order) if (m_names[e.index()] == n) return e; return {}; }

// ---- transforms -----------------------------------------------------------------------------------------------------
Entity World::parent(Entity e) const { return valid(e) ? m_parent[e.index()] : Entity{}; }
const vector<Entity>& World::children(Entity e) const { return valid(e) ? m_children[e.index()] : kNoChildren; }
void World::setParent(Entity e, Entity p, bool keep) {
    if (!valid(e) || e == p) return; for (Entity a = p; valid(a); a = parent(a)) if (a == e) return; // would create a cycle
    mat4 w = matrix(e); unlink(e); if (valid(p)) { m_parent[e.index()] = p; m_children[p.index()].push_back(e); }
    if (keep) { mat4 l = valid(p) ? inverseAffine(matrix(p)) * w : w; Transform t; decomposeTRS(l, t.position, t.rotation, t.scale); m_local[e.index()] = t; } markMoved(e.index()); m_revision++;
}
void World::markMoved(u32 i) { if (!m_moveMark[i]) { m_moveMark[i] = 1; m_moveQueue.push_back(i); } for (Entity c : m_children[i]) if (!m_moveMark[c.index()]) markMoved(c.index()); }
const Transform& World::local(Entity e) const { return valid(e) ? m_local[e.index()] : kIdentity; }
void World::setLocal(Entity e, const Transform& t) { if (!valid(e)) return; m_local[e.index()] = t; markMoved(e.index()); m_revision++; }
const mat4& World::matrix(Entity e) {
    if (!valid(e)) return kIdentityM; u32 i = e.index(); if (!m_moveMark[i]) return m_world[i];
    const Transform& t = m_local[i]; mat4 l = composeTRS(t.position, t.rotation, t.scale); m_world[i] = valid(m_parent[i]) ? matrix(m_parent[i]) * l : l; return m_world[i]; // the mark stays: updateTransforms still reports the move
}
float3 World::position(Entity e) { return matrix(e).position(); }
quat World::rotation(Entity e) { quat q = local(e).rotation; for (Entity p = parent(e); valid(p); p = parent(p)) q = local(p).rotation * q; return q; }
void World::setPosition(Entity e, float3 p) { if (!valid(e)) return; Transform t = local(e); Entity q = parent(e); t.position = valid(q) ? transformPoint(inverseAffine(matrix(q)), p) : p; setLocal(e, t); }
void World::setRotation(Entity e, quat r) { if (!valid(e)) return; Transform t = local(e); Entity q = parent(e); t.rotation = valid(q) ? normalize(conjugate(rotation(q)) * r) : normalize(r); setLocal(e, t); }
void World::setScale(Entity e, float3 s) { if (!valid(e)) return; Transform t = local(e); t.scale = s; setLocal(e, t); }
bool World::visible(Entity e) const { for (; valid(e); e = parent(e)) if (!m_visible[e.index()]) return false; return true; }
void World::setVisible(Entity e, bool v) { if (!valid(e) || bool(m_visible[e.index()]) == v) return; m_visible[e.index()] = v; std::function<void(Entity)> t = [&](Entity x) { touch(x); for (Entity c : children(x)) t(c); }; t(e); m_revision++; }
void World::updateTransforms() {
    if (m_moveQueue.empty()) return; m_moved.reserve(m_moved.size() + m_moveQueue.size());
    // Roots of moved subtrees are independent of each other: large batches run in parallel
    auto compute = [&](u32 i) { const Transform& t = m_local[i]; m_world[i] = composeTRS(t.position, t.rotation, t.scale); };
    vector<u32> flat, nested; for (u32 i : m_moveQueue) if (m_alive[i]) (valid(m_parent[i]) ? nested : flat).push_back(i);
    jobs::parallelFor(u32(flat.size()), 512, [&](u32 k) { compute(flat[k]); }); for (u32 i : flat) m_moveMark[i] = 0;
    std::function<void(u32)> resolve = [&](u32 i) { if (!m_moveMark[i]) return; Entity p = m_parent[i]; if (valid(p)) resolve(p.index()); const Transform& t = m_local[i]; mat4 l = composeTRS(t.position, t.rotation, t.scale); m_world[i] = valid(p) ? m_world[p.index()] * l : l; m_moveMark[i] = 0; }; for (u32 i : nested) resolve(i);
    const size_t first = m_moved.size(); for (u32 i : m_moveQueue) { m_moveMark[i] = 0; if (m_alive[i]) m_moved.push_back({i | u32(m_gen[i]) << 20}); } m_moveQueue.clear(); if (m_playing) m_shifted.insert(m_shifted.end(), m_moved.begin() + first, m_moved.end());
    if (m_moved.size() > m_gen.size() * 2) { std::sort(m_moved.begin(), m_moved.end(), [](Entity a, Entity b) { return a.id < b.id; }); m_moved.erase(std::unique(m_moved.begin(), m_moved.end()), m_moved.end()); } // nobody collects them
}

// ---- components -----------------------------------------------------------------------------------------------------
void World::touch(Entity e) { u32 i = e.index(); if (i < m_dirtyMark.size() && !m_dirtyMark[i]) { m_dirtyMark[i] = 1; m_dirty.push_back(e); } if (m_playing) m_physicsDirty.push_back(e); m_revision++; }
vector<Entity> World::takePhysicsDirty() { auto v = std::exchange(m_physicsDirty, {}); { const ComponentType *rb = findComponentType("RigidBody"), *cc = findComponentType("CharacterController"); auto k = std::partition(v.begin(), v.end(), [&](Entity e) { return !valid(e) || !m_idle[e.index()] || !((rb && getRaw(e, rb->id)) || (cc && getRaw(e, cc->id))); }); m_physicsDirty.assign(k, v.end()); v.erase(k, v.end()); } /* what can fall waits for the floor */ std::sort(v.begin(), v.end(), [](Entity a, Entity b) { return a.id < b.id; }); v.erase(std::unique(v.begin(), v.end()), v.end()); return v; }
vector<Entity> World::takeDirty() { for (Entity& e : m_dirty) { m_dirtyMark[e.index()] = 0; if (!valid(e) && m_alive[e.index()]) e = {e.index() | u32(m_gen[e.index()]) << 20}; /* the slot was freed and reused since */ } return std::exchange(m_dirty, {}); }
void* World::addRaw(Entity e, u32 type) {
    CORE_CHECK(valid(e), "adding a component to an invalid entity"); if (void* p = getRaw(e, type)) return p; const ComponentType* info = componentType(type); CORE_CHECK(info, "component type %u is not registered", type);
    if (type >= m_pools.size()) m_pools.resize(type + 1); Pool*& p = m_pools[type]; if (!p) p = new Pool{type, info}; p->info = info; u32 n = u32(p->entities.size());
    if (n == p->capacity) { u32 cap = max(16u, p->capacity * 2); u8* d = static_cast<u8*>(_aligned_malloc(size_t(cap) * info->size, 64)); for (u32 i = 0; i < n; i++) { info->move(d + size_t(i) * info->size, p->data + size_t(i) * info->size); info->destruct(p->data + size_t(i) * info->size); } _aligned_free(p->data); p->data = d; p->capacity = cap; }
    if (e.index() >= p->sparse.size()) p->sparse.resize(max<size_t>(e.index() + 1, m_gen.size()), ~0u); p->sparse[e.index()] = n; p->entities.push_back(e); void* c = p->data + size_t(n) * info->size; info->construct(c); touch(e); if (m_playing && info->start) m_pendingStart.push_back({e, type}); return c;
}
void* World::getRaw(Entity e, u32 type) const { Pool* p = pool(type); if (!p || e.index() >= p->sparse.size() || !valid(e)) return nullptr; u32 i = p->sparse[e.index()]; return i == ~0u ? nullptr : p->data + size_t(i) * p->info->size; }
void World::removeRaw(Entity e, u32 type) {
    Pool* p = pool(type); if (!p || e.index() >= p->sparse.size()) return; u32 i = p->sparse[e.index()]; if (i == ~0u) return; const u32 sz = p->info->size, last = u32(p->entities.size()) - 1; if (m_playing && p->info->stop) p->info->stop(p->data + size_t(i) * sz, *this, e);
    p->info->destruct(p->data + size_t(i) * sz); if (i != last) { p->info->move(p->data + size_t(i) * sz, p->data + size_t(last) * sz); p->info->destruct(p->data + size_t(last) * sz); p->entities[i] = p->entities[last]; p->sparse[p->entities[i].index()] = i; } p->entities.pop_back(); p->sparse[e.index()] = ~0u; touch(e);
}

// ---- simulation -----------------------------------------------------------------------------------------------------
void World::runStart() { m_playing = true; m_iterating++; for (u32 t = 0; t < m_pools.size(); t++) { Pool* p = m_pools[t]; if (p && p->info->start) { auto es = p->entities; for (Entity e : es) if (void* c = getRaw(e, t)) p->info->start(c, *this, e); } } m_iterating--; }
void World::runUpdate(f32 dt) {
    m_iterating++; auto starts = std::exchange(m_pendingStart, {}); for (auto& [e, t] : starts) if (void* c = getRaw(e, t)) { if (m_idle[e.index()]) m_pendingStart.push_back({e, t}); else componentType(t)->start(c, *this, e); }
    for (u32 t = 0; t < m_pools.size(); t++) if (Pool* p = m_pools[t]; p && p->info->update) { static thread_local vector<Entity> es; auto copy = p->entities; for (Entity e : copy) if (void* c = getRaw(e, t); c && !m_idle[e.index()]) p->info->update(c, *this, e, dt); }
    m_iterating--; flushKill();
}
void World::runFixedUpdate(f32 dt) { m_iterating++; for (u32 t = 0; t < m_pools.size(); t++) if (Pool* p = m_pools[t]; p && p->info->fixedUpdate) { auto copy = p->entities; for (Entity e : copy) if (void* c = getRaw(e, t); c && !m_idle[e.index()]) p->info->fixedUpdate(c, *this, e, dt); } m_iterating--; flushKill(); }
void World::runStop() { for (u32 t = 0; t < m_pools.size(); t++) if (Pool* p = m_pools[t]; p && p->info->stop) { auto copy = p->entities; for (Entity e : copy) if (void* c = getRaw(e, t)) p->info->stop(c, *this, e); } m_playing = false; m_pendingStart.clear(); m_physicsDirty.clear(); }
void World::send(Entity e, const string& s) { if (!valid(e)) return; m_iterating++; for (u32 t = 0; t < m_pools.size(); t++) if (Pool* p = m_pools[t]; p && p->info->event) if (void* q = getRaw(e, t)) p->info->event(q, *this, e, s); m_iterating--; flushKill(); }
void World::dispatchCollision(Entity a, Entity b, const Collision& c) { m_iterating++; for (int s = 0; s < 2; s++) { Entity x = s ? b : a, y = s ? a : b; Collision k = c; if (s) k.normal = -k.normal; for (u32 t = 0; t < m_pools.size(); t++) if (Pool* p = m_pools[t]; p && p->info->collision) if (void* q = getRaw(x, t); q && !m_idle[x.index()]) p->info->collision(q, *this, x, y, k); } m_iterating--; flushKill(); }

// ---- serialisation --------------------------------------------------------------------------------------------------
u32 World::stableId(Entity e) const { return valid(e) ? m_stable[e.index()] : 0; }
Entity World::byStableId(u32 id) const { if (id & 0x80000000u) { const string n = entityRefName(id); const Entity e = find(n); if (!e) CORE_WARN("no entity is called '%s'", n.c_str()); return e; } auto it = m_byStable.find(id); return it == m_byStable.end() ? Entity{} : Entity{it->second}; }
Json World::saveEntity(Entity e, bool kids) const {
    Json j = Json::object(); u32 i = e.index(); const Transform& t = m_local[i]; j.set("id", m_stable[i]).set("name", m_names[i]); if (!m_visible[i]) j.set("visible", false);
    if (t.position != float3()) j.set("position", t.position); if (!(t.rotation == quat())) j.set("rotation", t.rotation); if (t.scale != float3(1, 1, 1)) j.set("scale", t.scale);
    Json c = Json::object(); for (Pool* p : m_pools) if (p && p->info->size) if (void* d = getRaw(e, p->type)) { Json k = componentToJson(*p->info, d, true, m_playing); for (auto& f : p->info->fields) if (f.type == FieldType::EntityRef) { Entity r = *reinterpret_cast<Entity*>(static_cast<u8*>(d) + f.offset); if (r) k.set(f.name, stableId(r)); } c.set(p->info->name, std::move(k)); } if (c.size()) j.set("components", std::move(c));
    if (kids && !m_children[i].empty()) { const ComponentType* sub = findComponentType("SubScene"); const bool part = sub && getRaw(e, sub->id); Json a = Json::array(); for (Entity k : m_children[i]) if (!part || !(m_stable[k.index()] & kPart)) a.push(saveEntity(k)); if (a.size()) j.set("children", std::move(a)); } return j;
}
Entity World::refer(u32 id, Entity owner, u32 type, const FieldInfo& f) { if (!(id & 0x80000000u)) return byStableId(id); const string n = entityRefName(id); const Entity e = find(n); if (!e) m_missing.push_back({owner, type, f.name, n, false}); return e; }
void World::named(Entity e) {
    const string n = name(e); std::erase_if(m_missing, [&](const Missing& m) { if (m.name != n) return false; void* d = valid(m.owner) ? getRaw(m.owner, m.type) : nullptr; const ComponentType* t = componentType(m.type); if (d && t) for (auto& f : t->fields) if (m.field == f.name && f.type == FieldType::EntityRef) if (Entity& r = *reinterpret_cast<Entity*>(static_cast<u8*>(d) + f.offset); !r.id) { r = e; touch(m.owner); } return true; });
}
void World::reportMissing() { std::erase_if(m_missing, [&](const Missing& m) { return !valid(m.owner) || !getRaw(m.owner, m.type); }); for (auto& m : m_missing) if (!m.told) { m.told = true; const ComponentType* t = componentType(m.type); vector<string> names; for (Entity e : m_order) names.push_back(name(e)); CORE_WARN("%s: %s.%s, no entity is called '%s'%s", name(m.owner).c_str(), t ? t->name.c_str() : "?", m.field.c_str(), m.name.c_str(), closest(m.name, names).c_str()); } }
static vector<string> componentNames() { vector<string> n; for (u32 i = 0; i < componentTypeCount(); i++) if (auto* t = componentType(i); t && t->size) n.push_back(t->name); return n; }
Entity World::loadNode(const Json& j, Entity par, bool keep) {
    Entity e = create(j["name"].str("Entity"), par); const u32 i = e.index(), old = j["id"].u(); if (keep && old) { m_byStable.erase(m_stable[i]); if (m_stable[i] + 1 == m_nextStable) m_nextStable--; m_stable[i] = old; m_byStable[old] = e.id; if (old < kPart) m_nextStable = max(m_nextStable, old + 1); }
    Transform t; t.position = j["position"].f3(); if (auto* r = j.find("rotation")) t.rotation = r->size() == 4 ? normalize(quat{(*r)[0].f(), (*r)[1].f(), (*r)[2].f(), (*r)[3].f()}) : fromEuler(r->f3()); t.scale = j["scale"].f3({1, 1, 1}); m_local[i] = t; m_visible[i] = j["visible"].b(true);
    const Json& c = j["components"]; for (size_t k = 0; k < c.keys().size(); k++) { const ComponentType* ty = findComponentType(c.keys()[k]); if (!ty) { CORE_WARN("%s: no component '%s'%s", m_names[i].c_str(), c.keys()[k].c_str(), closest(c.keys()[k], componentNames()).c_str()); continue; } componentFromJson(*ty, addRaw(e, ty->id), c.items()[k]); } return e;
}
void World::linkNode(Entity x, const Json& s) { const Json& c = s["components"]; for (size_t k = 0; k < c.keys().size(); k++) if (auto* t = findComponentType(c.keys()[k])) if (void* d = getRaw(x, t->id)) for (auto& f : t->fields) if (f.type == FieldType::EntityRef) if (const Json* v = c.items()[k].find(f.name)) reinterpret_cast<Entity*>(static_cast<u8*>(d) + f.offset)->id = refer(v->isString() ? entityRefByName(v->str()) : v->u(), x, t->id, f).id; }
Entity World::loadEntity(const Json& root, Entity parent0, bool keepIds) {
    hash_map<u32, u32> idMap; std::function<Entity(const Json&, Entity)> build = [&](const Json& j, Entity par) { Entity e = loadNode(j, par, keepIds); if (u32 old = j["id"].u()) idMap[old] = e.id; for (auto& ch : j["children"].items()) build(ch, e); return e; };
    Entity e = build(root, parent0);
    std::function<void(Entity)> fix = [&](Entity x) { for (Pool* p : m_pools) if (p && p->info->size) if (void* d = getRaw(x, p->type)) for (auto& f : p->info->fields) if (f.type == FieldType::EntityRef) { Entity& r = *reinterpret_cast<Entity*>(static_cast<u8*>(d) + f.offset); if (!r.id) continue; if (r.id & 0x80000000u) { const string n = entityRefName(r.id); Entity hit; std::function<void(Entity)> look = [&](Entity k) { if (hit) return; if (name(k) == n) { hit = k; return; } for (Entity c : children(k)) look(c); }; look(e); r = hit ? hit : keepIds ? find(n) : refer(r.id, x, p->type, f); continue; } auto it = idMap.find(r.id); r = it != idMap.end() ? Entity{it->second} : byStableId(r.id); } for (Entity c : children(x)) fix(c); }; fix(e); return e;
}
void World::patchEntity(Entity e, const Json& j, bool exact) {
    if (!valid(e)) return; u32 i = e.index(); if (auto* n = j.find("name")) setName(e, n->str()); if (exact || j.has("visible")) setVisible(e, j["visible"].b(true)); Transform t = exact ? Transform{} : m_local[i];
    if (auto* p = j.find("position")) t.position = p->f3(); if (auto* r = j.find("rotation")) t.rotation = r->size() == 4 ? normalize(quat{(*r)[0].f(), (*r)[1].f(), (*r)[2].f(), (*r)[3].f()}) : fromEuler(r->f3()); if (auto* s = j.find("scale")) t.scale = s->f3({1, 1, 1}); if (exact || j.has("position") || j.has("rotation") || j.has("scale")) setLocal(e, t);
    const Json& c = j["components"]; if (exact) for (u32 k = 0; k < m_pools.size(); k++) if (Pool* p = m_pools[k]; p && p->info->size && getRaw(e, k) && !c.has(p->info->name)) removeRaw(e, k);
    for (size_t k = 0; k < c.keys().size(); k++) {
        const ComponentType* ty = findComponentType(c.keys()[k]); if (!ty) { CORE_WARN("%s: no component '%s'%s", name(e).c_str(), c.keys()[k].c_str(), closest(c.keys()[k], componentNames()).c_str()); continue; } const Json& v = c.items()[k]; if (v.isNull()) { removeRaw(e, ty->id); continue; }
        void* d = addRaw(e, ty->id); if (exact) { ty->destruct(d); ty->construct(d); } componentFromJson(*ty, d, v); for (auto& f : ty->fields) if (f.type == FieldType::EntityRef && v.has(f.name)) reinterpret_cast<Entity*>(static_cast<u8*>(d) + f.offset)->id = refer(v[f.name].isString() ? entityRefByName(v[f.name].str()) : v[f.name].u(), e, ty->id, f).id; touch(e);
    }
}
Json World::save() const { Json j = Json::object(); j.set("core", i32(kEngineVersion)).set("settings", settings); Json a = Json::array(); for (Entity e : m_order) if (!valid(m_parent[e.index()])) a.push(saveEntity(e)); j.set("entities", std::move(a)); return j; }
void World::load(const Json& j) {
    clear(); settings = j["settings"].isObject() ? j["settings"] : Json::object(); std::function<u32(const Json&)> top = [&](const Json& l) { u32 m = 0; for (auto& e : l.items()) { const u32 id = e["id"].u(); m = max(m, max(id < kPart ? id : 0u, top(e["children"]))); } return m; }; m_nextStable = max(top(j["entities"]) + 1, j["next"].u(1)); // entities without a number must not take one that comes later
    vector<std::pair<Entity, const Json*>> all; std::function<void(const Json&, Entity)> build = [&](const Json& l, Entity p) { for (auto& n : l.items()) { const Entity e = loadNode(n, p, true); all.push_back({e, &n}); build(n["children"], e); } }; build(j["entities"], {}); for (auto& [e, n] : all) linkNode(e, *n); m_revision++; reportMissing();
}
bool World::saveFile(string_view p) const { return save().save(p); }
bool World::loadFile(string_view p, string* error) { string e; Json j = Json::load(p, &e); if (!j.isObject()) { if (error) *error = e; CORE_ERROR("cannot load scene %s: %s", string(p).c_str(), e.c_str()); return false; } load(j); return true; }
} // namespace core
