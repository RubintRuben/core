#include "scene/timeline.h"
#include "app/game.h"
#include "audio/audio.h"
#include "platform/platform.h"
#include "ui/ui.h"
#include "assets/video.h"

namespace core {
namespace {
enum Kind : u8 { Position, Rotation, Scale, Visible, Field, At, LookAt, CameraCut, Event, Sound, Music, Video, Fade, Bars, TimeScale, Shake, Text }; // applied in this order: the text is drawn on top
enum Ease : u8 { Smooth, Linear, In, Out, InOut, Cut };
struct Stop { f32 t; float4 v; string name; Json raw; Ease ease = Smooth; };
struct Track { Kind kind; string entity; const ComponentType* type = nullptr; const FieldInfo* field = nullptr; bool numeric = false; int size = 3; vector<Stop> keys; };
struct Run { vector<Track> tracks; string source; f32 last = -1, length = 0; Entity camera; string video; bool cameraTaken = false, slowed = false; };
int numbers(FieldType t) { switch (t) { case FieldType::Float: case FieldType::Int: return 1; case FieldType::Float2: return 2; case FieldType::Float3: case FieldType::Color: return 3; case FieldType::Float4: return 4; default: return 0; } }
template <class V, class F> void order(V& v, F less) { for (size_t i = 1; i < v.size(); i++) for (size_t k = i; k > 0 && less(v[k], v[k - 1]); k--) std::swap(v[k], v[k - 1]); } // short lists, equal ones keep their order
float4 q4(quat q) { return {q.x, q.y, q.z, q.w}; }
}
struct Timelines::Impl {
    hash_map<u32, Run> runs; u32 generation = 0, tick = 0; bool cinematic = false, cut = false;
    void compile(Run& r, World& w, const Json& src, f32 length) {
        r.tracks.clear(); r.length = length; for (size_t i = 0; i < src.size(); i++) {
            const string& k = src.keys()[i]; Track t; static const std::pair<const char*, Kind> global[] = {{"camera", CameraCut}, {"sound", Sound}, {"music", Music}, {"video", Video}, {"text", Text}, {"fade", Fade}, {"bars", Bars}, {"timeScale", TimeScale}, {"shake", Shake}}; bool known = false; for (auto& [n, kind] : global) if (k == n) t.kind = kind, known = true;
            if (!known) { size_t dot = k.rfind('.'); if (dot == string::npos) { CORE_WARN("Timeline: '%s' has no property, for example Door.position", k.c_str()); continue; } const string what = k.substr(dot + 1); t.entity = k.substr(0, dot); static const std::pair<const char*, Kind> own[] = {{"position", Position}, {"rotation", Rotation}, {"scale", Scale}, {"visible", Visible}, {"lookAt", LookAt}, {"at", At}, {"event", Event}}; for (auto& [n, kind] : own) if (what == n) t.kind = kind, known = true;
                if (!known) { size_t d2 = t.entity.rfind('.'); const string comp = t.entity.substr(d2 == string::npos ? 0 : d2 + 1); t.type = findComponentType(comp); t.entity = d2 == string::npos ? "self" : t.entity.substr(0, d2); if (t.type) for (auto& f : t.type->fields) if (what == f.name) t.field = &f; if (!t.field) { CORE_WARN("Timeline: '%s' is not known", k.c_str()); continue; } t.kind = Field; t.size = numbers(t.field->type); t.numeric = t.size > 0; } }
            if (t.kind == Fade || t.kind == Bars || t.kind == TimeScale) t.size = 1; if (t.kind == Rotation) t.size = 4;
            const Json one = src.items()[i].isArray() ? src.items()[i] : Json(); for (auto& key : (one.isArray() ? one.items() : vector<Json>{Json(src.items()[i])})) {
                Stop s; Json v = key.isArray() ? key : Json::array(); if (!key.isArray()) { v.push(0); v.push(key); } s.t = v[0].f(); size_t n = v.size(); if (n > 2 && v[n - 1].isString() && t.kind != Text && t.kind != Sound && t.kind != Music && t.kind != Video) { static const char* names[] = {"smooth", "linear", "in", "out", "inout", "cut"}; const string e = toLower(v[n - 1].str()); for (int q = 0; q < 6; q++) if (e == names[q]) s.ease = Ease(q), n = min(n, v.size() - 1); }
                if (t.kind == Text && v[1].isString()) { Json u = Json::array(); u.push(v[0]); u.push(v[2].f(2 + f32(v[1].str().size()) * .06f)); u.push(v[1]); v = u; n = 3; } /* [time, "text"] stays as long as it takes to read */ if (v[1].isArray()) { Json u = Json::array(); u.push(v[0]); for (auto& x : v[1].items()) u.push(x); v = u; n = u.size(); } if (v[1].isString()) s.name = v[1].str(); for (size_t q = 1; q < n && q < 5; q++) (&s.v.x)[q - 1] = v[q].f(); s.raw = t.kind == Field ? v[1] : v; if (t.kind == Rotation && s.name.empty()) s.v = n >= 5 ? q4(normalize(quat{s.v.x, s.v.y, s.v.z, s.v.w})) : q4(fromEuler({s.v.x, s.v.y, s.v.z}));
                r.length = max(r.length, s.t + (t.kind == Text ? v[1].f() : 0.f)); t.keys.push_back(std::move(s)); }
            order(t.keys, [](const Stop& a, const Stop& b) { return a.t < b.t; }); if (!t.keys.empty()) r.tracks.push_back(std::move(t));
        } order(r.tracks, [](const Track& a, const Track& b) { return a.kind < b.kind; }); (void)w;
    }
    static Entity find(World& w, Entity self, const string& n) { return n == "self" || n.empty() ? self : n[0] >= '0' && n[0] <= '9' && n.find_first_not_of("0123456789") == string::npos ? w.byStableId(u32(atoi(n.c_str()))) : w.find(n); }
    // The value at a time; `get` turns a key into numbers. False before the first key
    template <class F> static bool sample(const Track& k, f32 t, int n, bool turn, F&& get, float4& out) {
        const auto& s = k.keys; if (t < s[0].t) return false; size_t i = 0; while (i + 1 < s.size() && s[i + 1].t <= t) i++; float4 a = get(s[i]); if (i + 1 >= s.size() || s[i + 1].ease == Cut) { out = a; return true; }
        const Stop& e = s[i + 1]; const f32 h = max(e.t - s[i].t, 1e-5f); f32 u = clamp((t - s[i].t) / h, 0.f, 1.f); auto side = [&](float4 v) { return turn && dot(v, a) < 0 ? v * -1.f : v; }; const float4 b = side(get(e));
        if (e.ease != Smooth) { u = e.ease == In ? u * u : e.ease == Out ? 1 - (1 - u) * (1 - u) : e.ease == InOut ? u * u * (3 - 2 * u) : u; out = a + (b - a) * u; return true; }
        const bool before = i > 0 && s[i].ease == Smooth, after = i + 2 < s.size() && s[i + 2].ease == Smooth; const float4 p = before ? side(get(s[i - 1])) : a, q = after ? side(get(s[i + 2])) : b; const f32 h0 = before ? max(s[i].t - s[i - 1].t, 1e-5f) : 1, h2 = after ? max(s[i + 2].t - e.t, 1e-5f) : 1;
        for (int c = 0; c < n; c++) { const f32 A = (&a.x)[c], B = (&b.x)[c], d = (B - A) / h, d0 = (A - (&p.x)[c]) / h0, d2 = ((&q.x)[c] - B) / h2; auto slope = [](f32 x, f32 y) { return x * y <= 0 ? 0.f : 2 * x * y / (x + y); }; const f32 m0 = before ? slope(d0, d) : 0, m1 = after ? slope(d, d2) : 0, u2 = u * u, u3 = u2 * u; (&out.x)[c] = A * (2 * u3 - 3 * u2 + 1) + B * (3 * u2 - 2 * u3) + h * (m0 * (u3 - 2 * u2 + u) + m1 * (u3 - u2)); } return true;
    }
    static bool passed(const Stop& s, f32 last, f32 now) { return s.t > last && s.t <= now; }
    void apply(World& w, Entity self, Run& r, f32 now, bool skipping) {
        const f32 last = r.last; for (auto& k : r.tracks) {
            float4 v; if (k.kind <= LookAt) {
                const Entity e = find(w, self, k.entity); if (!w.valid(e)) { if (last < 0) CORE_WARN("Timeline: no entity '%s'", k.entity.c_str()); continue; } auto jumped = [&] { for (auto& s : k.keys) if (s.ease == Cut && passed(s, last, now) && w.has<Camera>(e)) cut = true; };
                auto place = [&](const Stop& s) { if (s.name.empty()) return s.v; const Entity x = find(w, self, s.name); return float4(w.valid(x) ? w.position(x) : float3(), 0); }; auto turn = [&](const Stop& s) { if (s.name.empty()) return s.v; const Entity x = find(w, self, s.name); return w.valid(x) ? q4(w.rotation(x)) : q4(quat()); }; const bool named = std::any_of(k.keys.begin(), k.keys.end(), [](const Stop& s) { return !s.name.empty(); });
                if (k.kind == Position) { if (sample(k, now, 3, false, place, v)) { const float3 p{v.x, v.y, v.z}; if (named) w.setPosition(e, p); else { Transform t = w.local(e); if (!(t.position == p)) t.position = p, w.setLocal(e, t); } } jumped(); }
                else if (k.kind == Rotation) { if (sample(k, now, 4, true, turn, v)) { const quat q = normalize(quat{v.x, v.y, v.z, v.w}); if (named) w.setRotation(e, q); else { Transform t = w.local(e); if (!(t.rotation == q)) t.rotation = q, w.setLocal(e, t); } } }
                else if (k.kind == Scale) { if (sample(k, now, 3, false, place, v)) { Transform t = w.local(e); t.scale = {v.x, v.y, v.z}; w.setLocal(e, t); } }
                else if (k.kind == At) { if (sample(k, now, 3, false, place, v)) w.setPosition(e, {v.x, v.y, v.z}); if (sample(k, now, 4, true, turn, v)) w.setRotation(e, normalize(quat{v.x, v.y, v.z, v.w})); if (auto* c = w.get<Camera>(e)) if (sample(k, now, 1, false, [&](const Stop& s) { const Entity x = find(w, self, s.name); const Camera* o = w.valid(x) ? w.get<Camera>(x) : nullptr; return float4(o ? o->fov : c->fov, 0, 0, 0); }, v)) c->fov = v.x; jumped(); }
                else if (k.kind == LookAt) { if (sample(k, now, 3, false, place, v)) { const float3 d = float3(v.x, v.y, v.z) - w.position(e); if (lengthSq(d) > 1e-6f) w.setRotation(e, lookRotation(d)); } jumped(); }
                else if (k.kind == Visible) { const Stop* s = nullptr; for (auto& x : k.keys) if (x.t <= now) s = &x; if (s) w.setVisible(e, s->raw[1].b(true)); }
                else { void* c = w.getRaw(e, k.type->id); if (!c) { if (last < 0) CORE_WARN("Timeline: '%s' has no %s", k.entity.c_str(), k.type->name.c_str()); continue; } u8* p = static_cast<u8*>(c) + k.field->offset; bool changed = false;
                    if (k.numeric) { if (sample(k, now, k.size, false, [](const Stop& s) { return s.v; }, v)) { if (k.field->type == FieldType::Int) { const i32 x = i32(std::lround(v.x)); changed = *reinterpret_cast<i32*>(p) != x; *reinterpret_cast<i32*>(p) = x; } else { changed = memcmp(p, &v.x, size_t(k.size) * 4) != 0; memcpy(p, &v.x, size_t(k.size) * 4); } } }
                    else { const Stop* s = nullptr; for (auto& x : k.keys) if (passed(x, last, now)) s = &x; if (s) { fieldFromJson(*k.field, c, s->raw); if (k.field->type == FieldType::EntityRef) *reinterpret_cast<Entity*>(p) = find(w, self, s->name); changed = true; } }
                    if (changed && (k.type->id == componentId<Light>() || k.type->id == componentId<MeshRenderer>() || k.type->id == componentId<Collider>() || k.type->id == componentId<RigidBody>() || k.type->id == componentId<Tilemap>())) w.touch(e); }
                continue;
            }
            switch (k.kind) {
            case CameraCut: for (auto& s : k.keys) if (passed(s, last, now)) { const Entity e = find(w, self, s.name); if (!w.valid(e) || !w.has<Camera>(e)) { CORE_WARN("Timeline: '%s' is no camera", s.name.c_str()); continue; } if (!r.cameraTaken) r.camera = game::camera(), r.cameraTaken = true; w.each<Camera>([&](Entity x, Camera& c) { c.active = x == e; }); cut = true; } break;
            case Event: for (auto& s : k.keys) if (passed(s, last, now)) if (const Entity e = find(w, self, k.entity); w.valid(e)) w.send(e, s.name); break;
            case Sound: if (!skipping) for (auto& s : k.keys) if (passed(s, last, now)) audio().play(s.name, s.raw[2].f(1)); break; case Music: for (auto& s : k.keys) if (passed(s, last, now)) audio().music(s.name, s.raw[2].f(1)); break;
            case Video: for (auto& s : k.keys) if (passed(s, last, now)) { if (!r.video.empty()) video::stop(r.video); r.video = skipping ? "" : s.name; if (!skipping) video::play(s.name, false, s.raw[2].f(1)); } if (!r.video.empty()) { if (skipping || !video::playing(r.video)) { video::stop(r.video); r.video.clear(); break; } const float2 z = ui::screen(), q = video::size(r.video); ui::rect({}, z, {0, 0, 0, 1}); if (q.x > 0) { const f32 f = min(z.x / q.x, z.y / q.y); const float2 d = q * f; ui::image(r.video, (z - d) * .5f, d); } } break;
            case Shake: if (!skipping) for (auto& s : k.keys) if (passed(s, last, now)) game::shake(s.v.x, s.raw[2].f(.5f)); break; case TimeScale: if (sample(k, now, 1, false, [](const Stop& s) { return s.v; }, v)) game::setTimeScale(v.x), r.slowed = true; break;
            case Text: for (auto& s : k.keys) if (now >= s.t && now < s.t + s.v.x) { const float2 z = ui::screen(); ui::paragraph(s.raw[2].str(), {z.x * .5f, z.y * .87f}, z.x * .7f, {.size = 34, .align = ui::Align::Center}); } break;
            case Fade: if (sample(k, now, 1, false, [](const Stop& s) { return s.v; }, v) && v.x > 0) ui::rect({}, ui::screen(), {0, 0, 0, saturate(v.x)}); break; case Bars: if (sample(k, now, 1, false, [](const Stop& s) { return s.v; }, v) && v.x > 0) { const float2 z = ui::screen(); const f32 h = max((z.y - z.x / 2.39f) * .5f, z.y * .06f) * saturate(v.x); ui::rect({}, {z.x, h}, {0, 0, 0, 1}); ui::rect({0, z.y - h}, {z.x, h}, {0, 0, 0, 1}); } break;
            default: break; }
        } r.last = now;
    }
};
Timelines::Timelines() : m(std::make_unique<Impl>()) {} Timelines::~Timelines() = default; void Timelines::clear() { m->runs.clear(); m->cinematic = false; }
bool Timelines::cinematic() const { return m->cinematic; } bool Timelines::takeCut() { return std::exchange(m->cut, false); }
void Timelines::update(World& w, f32 dt, f32 real) {
    if (m->generation != w.generation()) { m->runs.clear(); m->generation = w.generation(); } m->cinematic = false; if (w.owners<Timeline>().empty()) return; m->tick++; vector<Entity> all(w.owners<Timeline>().begin(), w.owners<Timeline>().end());
    for (Entity e : all) {
        auto* t = w.get<Timeline>(e); if (!t || w.idle(e)) continue; if (!t->playing && !t->finished) { m->runs.erase(e.id); continue; } if (!t->playing) continue; auto it = m->runs.find(e.id);
        if (it == m->runs.end() || t->time == 0 || (m->tick & 31) == 0) { string s = t->tracks.dump(false); Run& r = m->runs[e.id]; if (r.source != s || it == m->runs.end()) { r.source = std::move(s); m->compile(r, w, t->tracks, t->length); if (it == m->runs.end()) r.last = t->time > 0 ? t->time : -1; } if (t->time == 0) r.last = -1; }
        Run& r = m->runs[e.id]; if (r.last > t->time) r.last = t->time; // set back by the game
        bool skip = t->skip; if (t->cinematic) { m->cinematic = true; skip |= t->skippable && t->time > .3f && (input::pressed(Key::Escape) || input::pressed(Key::Enter) || input::pressed(PadButton::B) || input::pressed(PadButton::Start)); } t->skip = false;
        const f32 now = skip ? r.length : t->time + (r.last < 0 ? 0 : (r.slowed ? real : dt) * t->speed); const bool over = now >= r.length; m->apply(w, e, r, min(now, r.length), skip); t = w.get<Timeline>(e); if (!t) continue; Run& q = m->runs[e.id]; const bool end = over && (skip || q.video.empty()); /* a film plays to its end */ t->time = max(min(now, q.length), 1e-6f);
        if (end) { if (t->loop && !skip) { t->time = max(now - q.length, 1e-6f); q.last = 0; for (auto& k : q.tracks) (void)k; q.last = -1; continue; } t->playing = false; t->finished = true; if (q.slowed) game::setTimeScale(1); if (q.cameraTaken) { w.each<Camera>([&](Entity x, Camera& c) { c.active = x == q.camera; }); m->cut = true; } m->runs.erase(e.id); w.send(e, "timeline.end"); }
    }
}
} // namespace core
