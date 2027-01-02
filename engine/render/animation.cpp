#include "render/animation.h"
#include "assets/assets.h"
#include "physics/physics.h"

namespace core {
const AnimClip* findClip(const ModelData& m, string_view name) { if (m.clips.empty()) return nullptr; if (name.empty()) return &m.clips[0]; for (auto& c : m.clips) if (c.name == name) return &c; for (auto& c : m.clips) if (containsNoCase(c.name, name)) return &c; return nullptr; }
struct Trs { float3 t; quat r; float3 s; };
static void sampleClip(const AnimClip& c, f32 time, vector<Trs>& pose) {
    for (auto& ch : c.channels) {
        if (ch.node < 0 || ch.node >= i32(pose.size()) || ch.times.empty()) continue; auto it = std::upper_bound(ch.times.begin(), ch.times.end(), time); size_t b = min<size_t>(it - ch.times.begin(), ch.times.size() - 1), a = b ? b - 1 : 0; if (it == ch.times.end()) a = b;
        f32 span = ch.times[b] - ch.times[a], t = span > 1e-9f ? saturate((time - ch.times[a]) / span) : 0; float4 x = ch.values[a], y = ch.values[b]; Trs& p = pose[ch.node];
        if (ch.path == 0) p.t = lerp(x.xyz(), y.xyz(), t); else if (ch.path == 2) p.s = lerp(x.xyz(), y.xyz(), t); else p.r = slerp({x.x, x.y, x.z, x.w}, {y.x, y.y, y.z, y.w}, t);
    }
}
static void globals(const ModelData& m, const vector<Trs>& p, Pose& out) {
    out.nodes.resize(p.size()); for (size_t i = 0; i < p.size(); i++) { mat4 l = composeTRS(p[i].t, p[i].r, p[i].s); i32 par = m.nodes[i].parent; if (par >= 0 && par < i32(i)) out.nodes[i] = out.nodes[par] * l; else if (par > i32(i)) { mat4 g = l; for (i32 q = par; q >= 0; q = m.nodes[q].parent) g = composeTRS(p[q].t, p[q].r, p[q].s) * g; out.nodes[i] = g; } else out.nodes[i] = l; }
}
static void rest(const ModelData& m, vector<Trs>& p) { p.resize(m.nodes.size()); for (size_t i = 0; i < p.size(); i++) p[i] = {m.nodes[i].t, m.nodes[i].r, m.nodes[i].s}; }
void restPose(const ModelData& m, Pose& out) { thread_local vector<Trs> p; rest(m, p); globals(m, p, out); }
void placeBones(const ModelData& m, Skeleton& s, Pose& out) {
    const size_t n = min(m.nodes.size(), out.nodes.size()); thread_local vector<mat4> was; thread_local vector<u8> set; was = out.nodes; set.assign(n, 0);
    for (auto& b : s.bones) { if (b.node < 0 || size_t(b.node) >= n || m.nodes[size_t(b.node)].name != b.bone) { b.node = -1; for (size_t i = 0; i < n; i++) if (m.nodes[i].name == b.bone) { b.node = i32(i); break; } if (b.node < 0) continue; } out.nodes[size_t(b.node)] = composeTRS(b.position, b.rotation, b.scale); set[size_t(b.node)] = 1; }
    for (bool again = true; again;) { again = false; for (size_t i = 0; i < n; i++) if (const i32 p = m.nodes[i].parent; !set[i] && p >= 0 && size_t(p) < n && set[size_t(p)]) { out.nodes[i] = out.nodes[size_t(p)] * (inverse(was[size_t(p)]) * was[i]); set[i] = 1; again = again || size_t(p) > i; } } // once is enough when parents come first
}
// ---- clips and blends "Idle@0; Walk@1.6; Run@5" ----
struct Mix { const AnimClip *a = nullptr, *b = nullptr; f32 t = 0, duration = 0; bool phase = false; };
static Mix resolve(const ModelData& m, const string& clip, f32 value) {
    Mix x; if (clip.find('@') == string::npos) { x.a = findClip(m, clip); if (x.a) x.duration = x.a->duration; return x; } x.phase = true; f32 lo = -1e30f, hi = 1e30f; const AnimClip *first = nullptr, *last = nullptr; f32 fv = 1e30f, lv = -1e30f;
    for (size_t i = 0; i < clip.size();) { size_t e = min(clip.find(';', i), clip.size()), at = clip.rfind('@', e); if (at != string::npos && at >= i && at < e) { size_t n = i; while (n < at && clip[n] == ' ') n++; size_t k = at; while (k > n && clip[k - 1] == ' ') k--; const AnimClip* c = findClip(m, string_view(clip).substr(n, k - n)); const f32 v = f32(atof(clip.c_str() + at + 1)); if (c) { if (v < fv) fv = v, first = c; if (v > lv) lv = v, last = c; if (v <= value && v > lo) lo = v, x.a = c; if (v > value && v < hi) hi = v, x.b = c; } } i = e + 1; }
    if (!x.a) x.a = first, x.b = nullptr; else if (!x.b) x.a = last; if (!x.a) return x; x.t = x.b ? saturate((value - lo) / max(hi - lo, 1e-6f)) : 0; x.duration = x.b ? lerp(x.a->duration, x.b->duration, x.t) : x.a->duration; return x;
}
static void mixPose(vector<Trs>& p, const vector<Trs>& q, f32 t) { for (size_t i = 0; i < p.size(); i++) { p[i].t = lerp(p[i].t, q[i].t, t); p[i].r = slerp(p[i].r, q[i].r, t); p[i].s = lerp(p[i].s, q[i].s, t); } }
static void evaluate(const ModelData& m, const Mix& x, f32 time, vector<Trs>& p) { rest(m, p); if (x.a) sampleClip(*x.a, x.phase ? time * x.a->duration : time, p); if (x.b && x.t > 0) { thread_local vector<Trs> q; rest(m, q); sampleClip(*x.b, x.phase ? time * x.b->duration : time, q); mixPose(p, q, x.t); } }
// ---- root motion: the horizontal way of the topmost node that travels ----
static i32 rootNode(const AnimClip& c) { i32 best = -1; for (auto& ch : c.channels) if (ch.path == 0 && !ch.values.empty() && ch.node >= 0 && (best < 0 || ch.node < best)) { AABB b; for (auto& v : ch.values) b.add(v.xyz()); if (maxComponent(b.extent()) > .02f) best = ch.node; } return best; }
static float3 channelAt(const AnimClip& c, i32 node, f32 time) { for (auto& ch : c.channels) if (ch.node == node && ch.path == 0 && !ch.times.empty()) { const size_t b = min<size_t>(std::upper_bound(ch.times.begin(), ch.times.end(), time) - ch.times.begin(), ch.times.size() - 1), a = b ? b - 1 : 0; const f32 span = ch.times[b] - ch.times[a]; return lerp(ch.values[a].xyz(), ch.values[b].xyz(), span > 1e-9f ? saturate((time - ch.times[a]) / span) : 0.f); } return {}; }
static mat4 parentRest(const ModelData& m, i32 node) { mat4 g; for (i32 q = m.nodes[node].parent; q >= 0; q = m.nodes[q].parent) g = composeTRS(m.nodes[q].t, m.nodes[q].r, m.nodes[q].s) * g; return g; }
static float3 travel(const ModelData& m, const AnimClip& c, f32 t0, f32 t1, bool wrapped) { const float3 walked = c.stride * (wrapped ? c.duration - t0 + t1 : t1 - t0); const i32 n = rootNode(c); if (n < 0) return walked; float3 d = wrapped ? channelAt(c, n, c.duration) - channelAt(c, n, t0) + channelAt(c, n, t1) - channelAt(c, n, 0) : channelAt(c, n, t1) - channelAt(c, n, t0); d = transformVector(parentRest(m, n), d); d.y = 0; return d + walked; }
static void pinRoot(const ModelData& m, const Mix& x, f32 time, vector<Trs>& p) { const i32 n = x.a ? rootNode(*x.a) : -1; if (n < 0) return; const f32 t = x.phase ? time * x.a->duration : time; const mat4 g = parentRest(m, n); float3 d = transformVector(g, channelAt(*x.a, n, t) - channelAt(*x.a, n, 0)); d.y = 0; p[n].t -= transformVector(inverse(g), d); }

void evaluatePose(const ModelData& m, const Animator& a, Pose& out) {
    thread_local vector<Trs> p, q; const Mix x = resolve(m, a.clip, a.value); evaluate(m, x, a.time, p); if (a.rootMotion) pinRoot(m, x, a.time, p);
    if (a.blend < 1) { const Mix y = resolve(m, a.previous, a.value); evaluate(m, y, a.previousTime, q); if (a.rootMotion) pinRoot(m, y, a.previousTime, q); mixPose(p, q, 1 - a.blend); }
    if (a.layerBlend > 0 && !a.layerCurrent.empty()) if (const AnimClip* c = findClip(m, a.layerCurrent)) {
        i32 root = -1; for (size_t i = 0; i < m.nodes.size(); i++) if (m.nodes[i].name == a.layerBone) { root = i32(i); break; } if (root < 0 && !a.layerBone.empty()) for (size_t i = 0; i < m.nodes.size(); i++) if (containsNoCase(m.nodes[i].name, a.layerBone)) { root = i32(i); break; }
        rest(m, q); sampleClip(*c, a.layerTime, q); thread_local vector<Trs> ref; if (a.additive) { rest(m, ref); sampleClip(*c, 0, ref); } const f32 w = a.layerBlend * saturate(a.layerWeight);
        for (size_t i = 0; i < p.size(); i++) { if (root >= 0) { i32 k = i32(i); while (k >= 0 && k != root) k = m.nodes[k].parent; if (k < 0) continue; } if (a.additive) { p[i].t += (q[i].t - ref[i].t) * w; p[i].r = normalize(p[i].r * slerp(quat{}, conjugate(ref[i].r) * q[i].r, w)); } else { p[i].t = lerp(p[i].t, q[i].t, w); p[i].r = slerp(p[i].r, q[i].r, w); p[i].s = lerp(p[i].s, q[i].s, w); } }
    } globals(m, p, out);
}
// ---- inverse kinematics on the finished pose, in model space ----
static quat fromTo(float3 a, float3 b) { a = normalize(a); b = normalize(b); const f32 d = dot(a, b); if (d < -.99999f) return axisAngle(std::fabs(a.y) < .9f ? cross(a, float3(0, 1, 0)) : cross(a, float3(1, 0, 0)), kPi); const float3 c = cross(a, b); return normalize(quat{c.x, c.y, c.z, 1 + d}); }
static void turn(const ModelData& m, Pose& p, i32 root, quat r, float3 pivot) { const mat4 t = composeTRS(pivot - rotate(r, pivot), r, {1, 1, 1}); for (size_t i = 0; i < p.nodes.size(); i++) { i32 k = i32(i); while (k >= 0 && k != root) k = m.nodes[k].parent; if (k == root) p.nodes[i] = t * p.nodes[i]; } }
static quat rotationOf(const mat4& m) { float3 t, s; quat q; decomposeTRS(m, t, q, s); return q; }
static void reach(const ModelData& m, Pose& p, i32 end, float3 target, float3 pole) {
    const i32 b = m.nodes[end].parent, a = b >= 0 ? m.nodes[b].parent : -1; if (a < 0) return; float3 A = p.nodes[a].position(), B = p.nodes[b].position(), C = p.nodes[end].position(); const f32 l1 = length(B - A), l2 = length(C - B); if (l1 < 1e-5f || l2 < 1e-5f) return; const float3 way = target - A; if (lengthSq(way) < 1e-10f) return;
    const f32 d = clamp(length(way), std::fabs(l1 - l2) + 1e-4f, (l1 + l2) * .9995f); float3 axis = cross(B - A, C - B); if (lengthSq(axis) < 1e-8f * l1 * l2) axis = cross(B - A, lengthSq(pole) > 0 ? -pole : float3(0, 0, -1)); if (lengthSq(axis) < 1e-12f) axis = {1, 0, 0}; axis = normalize(axis);
    const f32 want = std::acos(clamp((l1 * l1 + l2 * l2 - d * d) / (2 * l1 * l2), -1.f, 1.f)), now = std::acos(clamp(dot(normalize(A - B), normalize(C - B)), -1.f, 1.f)); turn(m, p, b, axisAngle(axis, now - want), B); C = p.nodes[end].position(); turn(m, p, a, fromTo(C - A, way), A);
    if (lengthSq(pole) > 0) { B = p.nodes[b].position(); const float3 n = normalize(way), k = B - A - n * dot(B - A, n), w = pole - n * dot(pole, n); if (lengthSq(k) > 1e-8f && lengthSq(w) > 1e-8f) { const f32 s = std::atan2(dot(cross(normalize(k), normalize(w)), n), dot(normalize(k), normalize(w))); turn(m, p, a, axisAngle(n, s), A); } }
}
void solveIk(const ModelData& m, World& w, Entity e, Pose& p, f32 dt) {
    const mat4& world = w.matrix(e); mat4 inv; bool any = false; f32 drop = 0; struct Foot { IkTarget* k; i32 n; float3 goal, normal; }; Foot feet[8]; int footCount = 0; auto node = [&](const string& name) { for (size_t i = 0; i < m.nodes.size(); i++) if (m.nodes[i].name == name) return i32(i); for (size_t i = 0; i < m.nodes.size(); i++) if (containsNoCase(m.nodes[i].name, name)) return i32(i); return -1; };
    for (int pass = 0; pass < 2; pass++) for (Entity c : w.children(e)) {
        IkTarget* k = w.get<IkTarget>(c); if (!k || k->weight <= 0 || k->bone.empty() || !w.visible(c)) continue; if (!any) { inv = inverse(world); any = true; } const i32 n = node(k->bone); if (n < 0) continue; const f32 weight = saturate(k->weight);
        if (k->mode == 2) { if (pass) continue; if (!physics().active() || footCount == 8) continue; const float3 foot = transformPoint(world, p.nodes[n].position()), base = world.position(); f32 off = 0; float3 up{0, 1, 0}; if (RayHit h = physics().raycast({foot.x, base.y + .6f, foot.z}, {0, -1, 0}, 1.2f, e)) { off = h.point.y - base.y; up = h.normal; } k->offset += (off - k->offset) * min(1.f, dt * 14); feet[footCount++] = {k, n, {}, up}; drop = min(drop, k->offset * weight); continue; }
        if (!pass) continue; const float3 goal = transformPoint(inv, w.position(c)); const mat4 now = p.nodes[n];
        if (k->mode == 0) { reach(m, p, n, lerp(now.position(), goal, weight), k->pole); if (k->matchRotation) { Pose r; restPose(m, r); const quat want = conjugate(w.rotation(e)) * w.rotation(c) * rotationOf(r.nodes[n]), has = rotationOf(p.nodes[n]); turn(m, p, n, slerp(quat{}, want * conjugate(has), weight), p.nodes[n].position()); } }
        else { Pose r; restPose(m, r); for (int s = 0; s < 2; s++) { const i32 b = s ? n : m.nodes[n].parent; if (b < 0) continue; const float3 f = rotate(rotationOf(p.nodes[n]) * conjugate(rotationOf(r.nodes[n])), normalize(k->forward)), to = normalize(goal - p.nodes[n].position()); const f32 angle = std::acos(clamp(dot(f, to), -1.f, 1.f)), limit = min(1.f, radians(k->maxAngle) / max(angle, 1e-4f)); if (s == 0 && angle > radians(k->maxAngle) * 1.8f) break; turn(m, p, b, slerp(quat{}, fromTo(f, to), limit * weight * (s ? 1.f : .35f)), p.nodes[b].position()); } }
    }
    if (footCount) { const float3 d = transformVector(inv, {0, drop, 0}); for (int i = 0; i < footCount; i++) { Foot& f = feet[i]; f.goal = p.nodes[f.n].position() + transformVector(inv, {0, f.k->offset * saturate(f.k->weight), 0}); } for (auto& n : p.nodes) { n.r[0].w += d.x; n.r[1].w += d.y; n.r[2].w += d.z; }
        for (int i = 0; i < footCount; i++) { Foot& f = feet[i]; reach(m, p, f.n, f.goal, f.k->pole); turn(m, p, f.n, slerp(quat{}, fromTo({0, 1, 0}, transformVector(inv, f.normal)), saturate(f.k->weight) * .8f), p.nodes[f.n].position()); } }
}
void getUp(const ModelData& m, Pose& p, f32 dt) {
    if (p.left <= 0 || p.from.size() != p.nodes.size()) { p.left = 0; return; } p.left -= dt; f32 t = 1 - saturate(p.left / max(p.total, 1e-3f)); t = t * t * (3 - 2 * t); const vector<mat4> to = p.nodes; vector<u8> done(to.size());
    auto mix = [&](auto& self, i32 n) -> void { if (done[n]) return; done[n] = 1; const i32 q = m.nodes[n].parent; if (q >= 0) self(self, q); const mat4 a = q < 0 ? p.from[n] : inverse(p.from[q]) * p.from[n], b = q < 0 ? to[n] : inverse(to[q]) * to[n]; Trs x, y; decomposeTRS(a, x.t, x.r, x.s); decomposeTRS(b, y.t, y.r, y.s); const mat4 l = composeTRS(lerp(x.t, y.t, t), slerp(x.r, y.r, t), lerp(x.s, y.s, t)); p.nodes[n] = q < 0 ? l : p.nodes[q] * l; }; for (size_t i = 0; i < to.size(); i++) mix(mix, i32(i));
}
void advanceAnimators(World& w, f32 dt) {
    struct Event { Entity e; string name; }; static vector<Event> events; events.clear(); struct Move { Entity e; float3 d; }; static vector<Move> moves; moves.clear();
    w.each<Animator, MeshRenderer>([&](Entity e, Animator& a, MeshRenderer& r) {
        if (r.model.path.empty()) return; ModelAsset* m = assets::model(r.model.path); if (m->state != AssetState::Ready) return; a.rootVelocity = {};
        if (a.clip != a.current) { if (a.started && a.blendTime > 0) { a.previous = a.current; a.previousTime = a.time; a.blend = 0; } else a.blend = 1; if (a.started) a.time = 0; a.current = a.clip; a.started = true; }
        auto fire = [&](const AnimClip& c, f32 t0, f32 t1, bool wrapped) { const Json& l = a.events[c.name]; for (size_t i = 0; i < l.size(); i++) { const f32 t = l[i][size_t(0)].f(); if (wrapped ? t >= t0 || t < t1 : t >= t0 && t < t1) events.push_back({e, l[i][size_t(1)].str()}); } };
        if (a.layer != a.layerCurrent && (a.layerBlend <= 0 || !a.layer.empty())) { a.layerCurrent = a.layer; a.layerTime = 0; a.layerFinished = false; }
        if (!a.playing) return; const f32 fade = a.blendTime > 0 ? dt / a.blendTime : 1;
        if (const AnimClip* c = a.layerCurrent.empty() ? nullptr : findClip(m->data, a.layerCurrent)) { const f32 t0 = a.layerTime; a.layerTime += dt * a.layerSpeed; bool wrap = false; if (c->duration > 0 && a.layerTime >= c->duration) { if (a.layerLoop) { a.layerTime = std::fmod(a.layerTime, c->duration); wrap = true; } else { a.layerTime = c->duration; a.layerFinished = true; } } const bool on = !a.layer.empty() && !(a.layerFinished && !a.layerLoop); a.layerBlend = clamp(a.layerBlend + (on ? fade : -fade), 0.f, 1.f); if (a.layerBlend <= 0 && a.layerFinished) a.layer = a.layerCurrent = ""; if (!a.events.isNull()) fire(*c, t0, a.layerTime, wrap); }
        const Mix x = resolve(m->data, a.clip, a.value); if (!x.a) return; const f32 length = x.phase ? 1.f : x.duration, step = x.phase ? dt * a.speed / max(x.duration, 1e-3f) : dt * a.speed, t0 = a.time; a.time += step; if (a.blend < 1) a.blend = min(a.blend + fade, 1.f); bool wrap = false;
        a.finished = false; if (length > 0) { if (a.loop || x.phase) { if (a.time >= length || a.time < 0) { a.time = std::fmod(a.time, length); if (a.time < 0) a.time += length; wrap = true; } } else if (a.time >= length) { a.time = length; a.finished = true; } }
        if (a.blend < 1) { const Mix y = resolve(m->data, a.previous, a.value); a.previousTime += y.phase ? dt * a.speed / max(y.duration, 1e-3f) : dt * a.speed; const f32 l = y.phase ? 1.f : y.duration; if (l > 0) a.previousTime = std::fmod(max(a.previousTime, 0.f), l); }
        if (step >= 0 && dt > 0) { const AnimClip& main = x.b && x.t > .5f ? *x.b : *x.a; const f32 k = x.phase ? main.duration : 1; if (a.events.size()) fire(main, t0 * k, a.time * k, wrap); if (a.rootMotion) { float3 d = travel(m->data, *x.a, t0 * (x.phase ? x.a->duration : 1), a.time * (x.phase ? x.a->duration : 1), wrap); if (x.b) d = lerp(d, travel(m->data, *x.b, t0 * x.b->duration, a.time * x.b->duration, wrap), x.t); d = transformVector(w.matrix(e), d); a.rootVelocity = d / dt; if (!w.has<CharacterController>(e) && !w.has<RigidBody>(e)) moves.push_back({e, d}); } }
    });
    for (auto& k : moves) w.setPosition(k.e, w.position(k.e) + k.d); for (auto& k : events) w.send(k.e, k.name);
}
} // namespace core
