#include "scene/streaming.h"
#include "assets/assets.h"
#include "physics/physics.h"
#include "base/file.h"
#include "base/jobs.h"
#include <thread>

namespace core {
namespace scenes {
static bool same(const Json& a, const Json& b) {
    if (a.type() != b.type() || a.size() != b.size()) return false; switch (a.type()) { case Json::Type::Number: case Json::Type::Bool: return a.f() == b.f() || a.number() == b.number(); case Json::Type::String: return a.str() == b.str(); default: break; }
    if (a.isObject()) { for (size_t i = 0; i < a.size(); i++) { const Json* o = b.keys()[i] == a.keys()[i] ? &b.items()[i] : b.find(a.keys()[i]); if (!o || !same(a.items()[i], *o)) return false; } return true; }
    for (size_t i = 0; i < a.size(); i++) if (!same(a[i], b[i])) return false; return true;
}
struct Flat { const Json* node; u32 parent; };
static void flatten(const Json& list, u32 parent, vector<Flat>& out) { for (auto& n : list.items()) { out.push_back({&n, parent}); flatten(n["children"], n["id"].u(), out); } }
Json canonical(const Json& entities) { World w; Json s = Json::object(); s.set("entities", entities); w.load(s); Json j = w.save(); return j["entities"]; }
Json diff(const Json& a, const Json& b) {
    vector<Flat> A, B; flatten(a, 0, A); flatten(b, 0, B); hash_map<u32, const Flat*> was, is; for (auto& f : A) was[(*f.node)["id"].u()] = &f; for (auto& f : B) is[(*f.node)["id"].u()] = &f; static const Json none;
    Json gone = Json::array(), changed = Json::array(), added = Json::array(); for (auto& f : A) if (const u32 id = (*f.node)["id"].u(); !is.count(id)) gone.push(id);
    for (auto& f : B) {
        const Json& n = *f.node; const u32 id = n["id"].u(); auto it = was.find(id); if (it == was.end()) { Json k = Json::object(); if (f.parent) k.set("parent", f.parent); for (size_t i = 0; i < n.size(); i++) if (n.keys()[i] != "children") k.set(n.keys()[i], n.items()[i]); added.push(std::move(k)); continue; }
        const Json& o = *it->second->node; Json k = Json::object(); k.set("id", id); if (it->second->parent != f.parent) k.set("parent", f.parent); for (const char* key : {"name", "visible", "position", "rotation", "scale"}) if (const Json &x = o[key], &y = n[key]; !same(x, y)) k.set(key, y);
        const Json &c = o["components"], &d = n["components"]; Json m = Json::object(); for (size_t i = 0; i < d.size(); i++) if (const Json* x = c.find(d.keys()[i]); !x || !same(*x, d.items()[i])) m.set(d.keys()[i], d.items()[i]); for (auto& key : c.keys()) if (!d.has(key)) m.set(key, none); if (m.size()) k.set("components", std::move(m)); if (k.size() > 1) changed.push(std::move(k));
    }
    Json r = Json::object(); if (gone.size()) r.set("removed", std::move(gone)); if (changed.size()) r.set("changed", std::move(changed)); if (added.size()) r.set("added", std::move(added)); return r;
}
Json patch(const Json& a, const Json& change) {
    struct Node { Json j; u32 parent; vector<u32> kids; bool dead = false; }; vector<Flat> A; flatten(a, 0, A); vector<Node> all; hash_map<u32, u32> at; auto shell = [](const Json& n) { Json k = Json::object(); for (size_t i = 0; i < n.size(); i++) if (n.keys()[i] != "children" && n.keys()[i] != "parent") k.set(n.keys()[i], n.items()[i]); return k; };
    for (auto& f : A) { at[(*f.node)["id"].u()] = u32(all.size()); all.push_back({shell(*f.node), f.parent}); } for (auto& i : change["removed"].items()) if (auto it = at.find(i.u()); it != at.end()) all[it->second].dead = true;
    for (auto& c : change["changed"].items()) if (auto it = at.find(c["id"].u()); it != at.end()) { // things that are no longer in the scene file are left out
        Node& n = all[it->second]; if (auto* p = c.find("parent")) n.parent = p->u(); for (size_t i = 0; i < c.size(); i++) { const string& k = c.keys()[i]; const Json& v = c.items()[i]; if (k == "id" || k == "parent") continue; if (k != "components") { if (v.isNull()) n.j.remove(k); else n.j.set(k, v); continue; } Json m = n.j["components"].isObject() ? n.j["components"] : Json::object(); for (size_t q = 0; q < v.size(); q++) if (v.items()[q].isNull()) m.remove(v.keys()[q]); else m.set(v.keys()[q], v.items()[q]); n.j.set("components", std::move(m)); } }
    for (auto& c : change["added"].items()) { at[c["id"].u()] = u32(all.size()); all.push_back({shell(c), c["parent"].u()}); }
    vector<u32> roots; for (u32 i = 0; i < all.size(); i++) if (!all[i].dead) { if (!all[i].parent) roots.push_back(i); else if (auto it = at.find(all[i].parent); it != at.end() && it->second != i) all[it->second].kids.push_back(i); }
    std::function<Json(u32, u32)> build = [&](u32 i, u32 depth) { Json j = std::move(all[i].j); if (!all[i].kids.empty() && depth < 500) { Json k = Json::array(); for (u32 c : all[i].kids) k.push(build(c, depth + 1)); j.set("children", std::move(k)); } return j; }; Json out = Json::array(); for (u32 r : roots) out.push(build(r, 0)); return out;
}
Json read(string_view path, i32 slot) {
    string e; Json j = Json::load(assets::sourcePath(path), &e); if (!j.isObject()) { CORE_ERROR("scene %s: %s", string(path).c_str(), e.empty() ? "cannot be read" : e.c_str()); return Json::array(); } Json list = j["entities"].isArray() ? j["entities"] : Json::array(); if (slot < 0) return list;
    u32 top = 0; hash_map<string, u32> names; std::function<void(Json&)> number = [&](Json& l) { for (auto& n : l.items()) { if (!n["id"].u()) n.set("id", ++top); if (const string& s = n["name"].str(); !s.empty()) names.emplace(s, n["id"].u()); if (n.has("children")) { Json k = n["children"]; number(k); n.set("children", std::move(k)); } } };
    std::function<void(const Json&)> highest = [&](const Json& l) { for (auto& n : l.items()) { top = max(top, n["id"].u()); highest(n["children"]); } }; highest(list); number(list); if (top > 0xFFFF) CORE_WARN("%s: the numbers of the entities go beyond 65535, too many for a SubScene", string(path).c_str()); const u32 base = World::kPart | u32(slot) << 16;
    std::function<void(Json&)> map = [&](Json& l) { for (auto& n : l.items()) { n.set("id", base | (n["id"].u() & 0xFFFF)); if (n.has("components")) { Json c = n["components"]; for (size_t i = 0; i < c.size(); i++) if (auto* t = findComponentType(c.keys()[i])) for (auto& f : t->fields) if (f.type == FieldType::EntityRef) if (const Json* v = c.items()[i].find(f.name)) { if (v->isNumber() && v->u()) c.items()[i].set(f.name, base | (v->u() & 0xFFFF)); else if (v->isString()) if (auto it = names.find(v->str()); it != names.end()) c.items()[i].set(f.name, base | (it->second & 0xFFFF)); } n.set("components", std::move(c)); } if (n.has("children")) { Json k = n["children"]; map(k); n.set("children", std::move(k)); } } }; map(list); return list;
}
} // namespace scenes

struct PartChange { std::atomic<bool> done{false}; Json change; };
struct Reading { std::atomic<bool> done{false}; Json list; vector<std::pair<const Json*, i32>> order; vector<string> models, materials; };
struct Part { enum S : u8 { Reads, Fills, Ready, Leaves }; S state = Reads; Entity owner; u32 slot; string path; bool keep = true; std::shared_ptr<Reading> read; vector<Entity> made; u32 next = 0; vector<Entity> roots; Json now = Json::array(); };
struct Streaming::Impl {
    vector<std::unique_ptr<Part>> parts; hash_map<u32, std::shared_ptr<PartChange>> changes; std::atomic<int> jobs{0}; Json pendingRestore; u32 generation = ~0u; f32 ms = 0; u32 want = 0, have = 0;
    static u32 slotOf(u32 id) { return id && id < 0x4000 ? id : ((id * 2654435761u) >> 18) & 0x3FFF; }
    Part* of(Entity e) { for (auto& p : parts) if (p->owner == e) return p.get(); return nullptr; }
    void background(std::function<void()> f) { jobs++; jobs::background([this, f = std::move(f)] { f(); jobs--; }); }
    void open(World& w, Entity e, const SubScene& s) {
        auto p = std::make_unique<Part>(); p->owner = e; p->slot = slotOf(w.stableId(e)); p->path = s.scene.path; p->keep = s.keep; for (auto& o : parts) if (o->slot == p->slot) { CORE_WARN("SubScene '%s' and '%s' use the same numbers, give one of them another id", w.name(e).c_str(), w.name(o->owner).c_str()); return; }
        auto r = p->read = std::make_shared<Reading>(); auto it = changes.find(p->slot); auto change = it == changes.end() ? nullptr : it->second; background([r, change, path = p->path, slot = p->slot] {
            Json l = scenes::read(path, i32(slot)); if (change) { while (!change->done) std::this_thread::sleep_for(std::chrono::milliseconds(1)); if (change->change.size()) l = scenes::patch(scenes::canonical(l), change->change); } r->list = std::move(l);
            hash_map<string, bool> seen; std::function<void(const Json&, i32)> walk = [&](const Json& k, i32 parent) { for (auto& n : k.items()) { const i32 i = i32(r->order.size()); r->order.push_back({&n, parent}); const Json& c = n["components"]; const string& m = c["MeshRenderer"]["model"].str(); if (!m.empty() && m.rfind("mem:", 0) != 0) { const bool body = c.has("RigidBody"), moves = body && toLower(c["RigidBody"]["motion"].str("Dynamic")) != "static"; if (seen.emplace(m, true).second) r->models.push_back(m); const string kind = toLower(c["Collider"]["shape"].str("Auto"));
                if ((body || c.has("Collider")) && m != "core:cube" && m != "core:sphere" && (kind == "auto" || kind == "mesh" || kind == "convexhull") && seen.emplace(m + (moves || kind == "convexhull" ? "|c" : "|m"), true).second) Physics::prepareShape(m, moves || kind == "convexhull"); } for (auto& q : c["MeshRenderer"]["materials"].items()) if (!q.str().empty() && seen.emplace(q.str(), true).second) r->materials.push_back(q.str()); walk(n["children"], i); } }; walk(r->list, -1); r->done = true; });
        parts.push_back(std::move(p));
    }
    // One step of the work on a part; true when there is more to do right now
    bool step(World& w, Part& p, f64 end) {
        if (p.state == Part::Reads) { if (!p.read->done) return false; for (auto& m : p.read->models) assets::model(m); for (auto& m : p.read->materials) assets::material(m); p.made.reserve(p.read->order.size()); p.state = Part::Fills; return true; }
        if (p.state == Part::Fills) {
            auto& o = p.read->order; for (u32 n = 0; p.next < o.size(); p.next++, n++) { if ((n & 7) == 7 && timeSeconds() > end) return true; const Entity e = w.loadNode(*o[p.next].first, o[p.next].second < 0 ? p.owner : p.made[o[p.next].second], true); w.setIdle(e, true); p.made.push_back(e); }
            for (size_t i = 0; i < o.size(); i++) if (w.valid(p.made[i])) w.linkNode(p.made[i], *o[i].first); for (Entity e : p.made) if (w.valid(e)) w.setIdle(e, false); if (auto* s = w.get<SubScene>(p.owner)) { s->loaded = true; s->entities = i32(p.made.size()); } p.state = Part::Ready; p.made = {}; p.read = nullptr; if (w.playing()) w.send(p.owner, "part.loaded"); return false;
        }
        if (p.state == Part::Leaves) {
            vector<Entity> dead; while (!p.roots.empty()) { const Entity e = p.roots.back(); p.roots.pop_back(); if (w.valid(e)) { if (p.keep) p.now.push(w.saveEntity(e)); dead.push_back(e); } if (timeSeconds() > end) break; } w.destroy(dead); if (!p.roots.empty()) return true; if (p.keep) { auto c = std::make_shared<PartChange>(); changes[p.slot] = c; background([c, now = std::move(p.now), path = p.path, slot = p.slot] { c->change = scenes::diff(scenes::canonical(scenes::read(path, i32(slot))), now); c->done = true; }); }
            std::erase_if(parts, [&](auto& q) { return q.get() == &p; }); return false;
        }
        return false;
    }
    void leave(World& w, Part& p, bool keep) {
        if (p.state == Part::Leaves) return; p.keep &= keep && p.state == Part::Ready; p.roots.clear(); if (w.valid(p.owner)) { for (Entity c : w.children(p.owner)) if (w.stableId(c) & World::kPart) p.roots.push_back(c); if (auto* s = w.get<SubScene>(p.owner)) { s->loaded = false; s->entities = 0; } if (w.playing() && p.state == Part::Ready) w.send(p.owner, "part.unloaded"); }
        std::function<void(Entity)> rest = [&](Entity e) { w.setIdle(e, true); for (Entity c : w.children(e)) rest(c); }; for (Entity e : p.roots) rest(e); p.state = Part::Leaves;
    }
};
Streaming::Streaming() : m(std::make_unique<Impl>()) {} Streaming::~Streaming() { wait(); }
void Streaming::wait() { while (m->jobs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
bool Streaming::busy() const { return m->want > m->have || std::any_of(m->parts.begin(), m->parts.end(), [](auto& p) { return p->state != Part::Ready; }); }
f32 Streaming::progress() const { return m->want ? f32(m->have) / f32(m->want) : 1.f; } u32 Streaming::loaded() const { return m->have; } f32 Streaming::ms() const { return m->ms; }
void Streaming::restore(Json p) { m->pendingRestore = std::move(p); }
void Streaming::update(World& w, float3 at, bool playing, bool wait) {
    const f64 t0 = timeSeconds(); if (m->generation != w.generation()) { m->generation = w.generation(); m->parts.clear(); m->changes.clear(); m->want = m->have = 0; const Json r = std::exchange(m->pendingRestore, {}); for (size_t i = 0; i < r.size(); i++) { auto c = std::make_shared<PartChange>(); c->change = r.items()[i]; c->done = true; m->changes[u32(atoi(r.keys()[i].c_str()))] = c; } }
    if (w.owners<SubScene>().empty() && m->parts.empty()) { m->ms = 0; return; }
    for (int round = 0;; round++) {
        m->want = m->have = 0; bool urgent = wait; for (auto& p : m->parts) if (p->state != Part::Leaves && (!w.valid(p->owner) || !w.has<SubScene>(p->owner))) m->leave(w, *p, false); vector<Entity> todo(w.owners<SubScene>().begin(), w.owners<SubScene>().end());
        for (Entity e : todo) {
            SubScene& s = *w.get<SubScene>(e); Part* p = m->of(e); f32 d = 0; if (s.distance > 0) { const float3 q = core::abs(at - w.position(e)) - s.size * .5f; d = length(max(q, float3(0.f))); } const bool on = s.load && !s.scene.path.empty() && w.visible(e) && (s.distance <= 0 || d < s.distance * (p && p->state != Part::Leaves ? 1.15f : 1.f));
            if (p && p->state != Part::Leaves && (!on || p->path != s.scene.path)) { m->leave(w, *p, playing && p->path == s.scene.path); continue; } if (!on) continue; m->want++; if (!p) { s.loaded = false; s.entities = 0; if (wait || (m->jobs < 3 && !w.idle(e))) m->open(w, e, s); p = m->of(e); if (!p) continue; } if (p->state == Part::Ready) m->have++; else if (playing && p->state < Part::Ready && d < s.distance * .25f) urgent = true; // rather a short stop than falling through the floor
        }
        const f64 end = urgent ? 1e30 : t0 + .001; bool again = false; for (size_t i = 0; i < m->parts.size();) { Part* p = m->parts[i].get(); while (m->step(w, *p, end)) if (timeSeconds() > end) break; if (i < m->parts.size() && m->parts[i].get() == p) i++; if (timeSeconds() > end) break; } for (auto& p : m->parts) again |= p->state != Part::Ready; again |= m->have < m->want;
        if (!urgent || !again || timeSeconds() - t0 > 30) break; std::this_thread::sleep_for(std::chrono::microseconds(200));
    } m->ms = f32(timeSeconds() - t0) * 1000;
}
Streaming::State Streaming::collect(World& w) {
    State s; for (size_t i = 0; i < m->parts.size();) { Part* p = m->parts[i].get(); if (p->state == Part::Leaves) { while (m->step(w, *p, 1e30)) {} continue; } i++; } hash_map<u32, bool> here;
    for (auto& p : m->parts) if (p->state == Part::Ready && p->keep && w.valid(p->owner)) { Json l = Json::array(); for (Entity c : w.children(p->owner)) if (w.stableId(c) & World::kPart) l.push(w.saveEntity(c)); s.loaded.push_back({p->slot, p->path, std::move(l)}); here[p->slot] = true; }
    for (auto& [k, c] : m->changes) if (!here.count(k)) s.away.push_back({k, c}); return s;
}
Json Streaming::finish(State s) { Json r = Json::object(); for (auto& [slot, c] : s.away) { while (!c->done) std::this_thread::sleep_for(std::chrono::milliseconds(1)); if (c->change.size()) r.set(std::to_string(slot), c->change); } for (auto& [slot, path, l] : s.loaded) { Json d = scenes::diff(scenes::canonical(scenes::read(path, i32(slot))), l); if (d.size()) r.set(std::to_string(slot), std::move(d)); } return r; }
} // namespace core
