#include "editor.h"
#include "ImGuizmo.h"
#include "render/renderer.h"
#include <windows.h>

namespace core::editor {
using namespace color;
static ImVec2 iv(float2 v) { return {v.x, v.y}; }

// ---- drawing over the scene -------------------------------------------------------------------------------------------------
bool Editor::toScreen(float3 p, float2& o) const { float3 v = transformPoint(m_viewMat, p); if (v.z > -.01f) return false; o = m_viewPos + float2((v.x / (-v.z * m_tanX) * .5f + .5f) * m_viewSize.x, (.5f - v.y / (-v.z * m_tanY) * .5f) * m_viewSize.y); return true; }
void Editor::line3(float3 a, float3 b, ImU32 c, f32 t) {
    float3 va = transformPoint(m_viewMat, a), vb = transformPoint(m_viewMat, b); const f32 n = -.02f; if (va.z > n && vb.z > n) return; if (va.z > n) va = lerp(va, vb, (n - va.z) / (vb.z - va.z)); if (vb.z > n) vb = lerp(vb, va, (n - vb.z) / (va.z - vb.z));
    auto s = [&](float3 v) { return ImVec2(m_viewPos.x + clamp(v.x / (-v.z * m_tanX) * .5f + .5f, -20.f, 20.f) * m_viewSize.x, m_viewPos.y + clamp(.5f - v.y / (-v.z * m_tanY) * .5f, -20.f, 20.f) * m_viewSize.y); }; ImGui::GetWindowDrawList()->AddLine(s(va), s(vb), c, t * gui::g_scale);
}
void Editor::circle3(float3 c, float3 u, float3 v, f32 r, ImU32 col) { const int N = 48; float3 p = c + u * r; for (int i = 1; i <= N; i++) { f32 a = 2 * kPi * f32(i) / N; float3 q = c + (u * std::cos(a) + v * std::sin(a)) * r; line3(p, q, col); p = q; } }
void Editor::overlays(float2, float2) {
    World& w = app.world; auto* d = ImGui::GetWindowDrawList(); const ImU32 accent = rgb(kAccent, 230), soft = rgb(0xFFFFFF, 110);
    for (Entity e : app.selection) {
        if (!w.valid(e)) continue; const mat4 m = w.matrix(e); float3 p = w.position(e); quat q = w.rotation(e); float3 X = rotate(q, {1, 0, 0}), Y = rotate(q, {0, 1, 0}), Z = rotate(q, {0, 0, 1}), F = -Z;
        if (auto* l = w.get<Light>(e)) {
            if (l->type == 0) { circle3(p, {1, 0, 0}, {0, 1, 0}, l->range, soft); circle3(p, {1, 0, 0}, {0, 0, 1}, l->range, soft); circle3(p, {0, 1, 0}, {0, 0, 1}, l->range, soft); }
            else if (l->type == 1) { for (int k = 0; k < 2; k++) { f32 a = radians(k ? l->outerAngle : l->innerAngle), len = min(l->range, 25.f), r = len * std::sin(a); float3 c = p + F * (len * std::cos(a)); circle3(c, X, Y, r, k ? accent : soft); if (k) for (int i = 0; i < 4; i++) line3(p, c + (i < 2 ? X : Y) * (i & 1 ? -r : r), accent); } }
            else { float3 a = X * (l->size.x / 2), b = Y * (l->size.y / 2); line3(p - a - b, p + a - b, accent); line3(p + a - b, p + a + b, accent); line3(p + a + b, p - a + b, accent); line3(p - a + b, p - a - b, accent); line3(p, p + F * .6f, accent); }
        }
        if (auto* c = w.get<Camera>(e)) { f32 L = 1.2f, h = std::tan(radians(c->fov) / 2) * L, r = h * m_viewSize.x / max(m_viewSize.y, 1.f); float3 k[4] = {F * L + X * r + Y * h, F * L - X * r + Y * h, F * L - X * r - Y * h, F * L + X * r - Y * h}; for (int i = 0; i < 4; i++) { line3(p, p + k[i], accent); line3(p + k[i], p + k[(i + 1) & 3], accent); } }
        if (auto* c = w.get<Collider>(e); c && c->shape != 0 && c->shape != 4 && c->shape != 5) {
            const ImU32 g = rgb(kGood, 220); const Transform t = [&] { Transform r; decomposeTRS(m, r.position, r.rotation, r.scale); return r; }(); float3 ctr = transformPoint(m, c->center), s = t.scale; auto P = [&](float3 v) { return ctr + rotate(t.rotation, v); };
            if (c->shape == 1) { float3 h = c->size * s * .5f; for (int i = 0; i < 4; i++) { f32 a = i & 1 ? 1.f : -1.f, b = i & 2 ? 1.f : -1.f; line3(P({-h.x, a * h.y, b * h.z}), P({h.x, a * h.y, b * h.z}), g); line3(P({a * h.x, -h.y, b * h.z}), P({a * h.x, h.y, b * h.z}), g); line3(P({a * h.x, b * h.y, -h.z}), P({a * h.x, b * h.y, h.z}), g); } }
            else { f32 r = c->size.x * .5f * max(std::fabs(s.x), max(std::fabs(s.y), std::fabs(s.z))), half = c->shape == 3 ? max(c->size.y * .5f * std::fabs(s.y) - r, 0.f) : 0; for (f32 o : {-half, half}) circle3(P({0, o, 0}), rotate(t.rotation, {1, 0, 0}), rotate(t.rotation, {0, 0, 1}), r, g); if (half == 0) { circle3(ctr, X, Y, r, g); circle3(ctr, Z, Y, r, g); } else for (int i = 0; i < 4; i++) { float3 o = i < 2 ? float3(i & 1 ? r : -r, 0, 0) : float3(0, 0, i & 1 ? r : -r); line3(P(o - float3(0, half, 0)), P(o + float3(0, half, 0)), g); } }
        }
        if (auto* c = w.get<CharacterController>(e)) { const ImU32 g = rgb(kGood, 220); f32 r = c->radius; for (f32 y : {r, c->height - r}) circle3(p + float3(0, y, 0), {1, 0, 0}, {0, 0, 1}, r, g); for (int i = 0; i < 4; i++) { float3 o = i < 2 ? float3(i & 1 ? r : -r, 0, 0) : float3(0, 0, i & 1 ? r : -r); line3(p + o + float3(0, r, 0), p + o + float3(0, c->height - r, 0), g); } circle3(p + float3(0, r, 0), {1, 0, 0}, {0, 1, 0}, r, g); circle3(p + float3(0, c->height - r, 0), {1, 0, 0}, {0, 1, 0}, r, g); }
        if (auto* a = w.get<AudioSource>(e); a && a->spatial) { circle3(p, {1, 0, 0}, {0, 0, 1}, a->minDistance, soft); circle3(p, {1, 0, 0}, {0, 0, 1}, a->maxDistance, soft); }
    }
    if (cfg.icons) for (Entity e : w.entities()) { // things without a mesh get a clickable icon
        if (w.has<MeshRenderer>(e) || !(w.has<Light>(e) || w.has<Camera>(e) || w.has<AudioSource>(e) || w.has<Environment>(e))) continue; float2 s; if (w.has<Environment>(e) || !toScreen(w.position(e), s) || s.x < m_viewPos.x || s.y < m_viewPos.y || s.x > m_viewPos.x + m_viewSize.x || s.y > m_viewPos.y + m_viewSize.y) continue;
        ImU32 tint = 0; const char* ic = entityIcon(e, tint); f32 r = px(13); ImVec2 c{std::floor(s.x), std::floor(s.y)}; d->AddCircleFilled(c, r, rgb(0x141518, 190)); d->AddCircle(c, r, app.selected(e) ? rgb(kAccent) : rgb(0xFFFFFF, 60), 0, px(app.selected(e) ? 2 : 1)); ImVec2 t = ImGui::CalcTextSize(ic); d->AddText({std::floor(c.x - t.x / 2), std::floor(c.y - t.y / 2)}, tint ? tint : rgb(kText), ic);
    }
}

// ---- camera -----------------------------------------------------------------------------------------------------------------
void Editor::cameraControl(bool hovered, float2 size) {
    auto& io = ImGui::GetIO(); View& v = app.editView; f32 dt = min(io.DeltaTime, .05f); static int mode = 0; // 1 look, 2 pan, 3 orbit
    if (!mode && hovered) { if (ImGui::IsMouseClicked(1)) mode = 1; else if (ImGui::IsMouseClicked(2)) mode = 2; else if (io.KeyAlt && ImGui::IsMouseClicked(0)) mode = 3; if (mode) { POINT p; GetCursorPos(&p); m_cursor[0] = p.x; m_cursor[1] = p.y; ImGui::SetWindowFocus(); } }
    if ((mode == 1 && !ImGui::IsMouseDown(1)) || (mode == 2 && !ImGui::IsMouseDown(2)) || (mode == 3 && !ImGui::IsMouseDown(0))) mode = 0; m_flying = mode != 0; float2 delta;
    if (mode) { if (app.window) { POINT p; if (app.window->focused() && GetCursorPos(&p)) { delta = {f32(p.x - m_cursor[0]), f32(p.y - m_cursor[1])}; SetCursorPos(m_cursor[0], m_cursor[1]); } ImGui::SetMouseCursor(ImGuiMouseCursor_None); } else delta = {io.MouseDelta.x, io.MouseDelta.y}; }
    float3 fwd = rotate(v.rotation, {0, 0, -1}), right = rotate(v.rotation, {1, 0, 0}), up = rotate(v.rotation, {0, 1, 0});
    if ((mode == 1 || mode == 3) && (delta.x != 0 || delta.y != 0)) { float3 pivot = v.position + fwd * m_focusDistance, e = toEuler(v.rotation); e.y -= delta.x * .14f; e.x = clamp(e.x - delta.y * .14f, -89.f, 89.f); e.z = 0; v.rotation = fromEuler(e); if (mode == 3) v.position = pivot - rotate(v.rotation, {0, 0, -1}) * m_focusDistance; }
    if (mode == 2) { f32 k = 2 * std::tan(radians(v.fov) / 2) * max(m_focusDistance, .5f) / max(size.y, 1.f); v.position += (right * -delta.x + up * delta.y) * k; }
    float3 want; if (mode == 1 && !io.WantTextInput) { auto key = [](ImGuiKey k) { return ImGui::IsKeyDown(k) ? 1.f : 0.f; }; want = fwd * (key(ImGuiKey_W) - key(ImGuiKey_S)) + right * (key(ImGuiKey_D) - key(ImGuiKey_A)) + float3(0, 1, 0) * (key(ImGuiKey_E) - key(ImGuiKey_Q)); if (length(want) > 1e-3f) want = normalize(want) * (cfg.cameraSpeed * (io.KeyShift ? 4.f : io.KeyCtrl ? .25f : 1.f)); if (io.MouseWheel != 0) { cfg.cameraSpeed = clamp(cfg.cameraSpeed * std::pow(1.2f, io.MouseWheel), .05f, 500.f); m_speedShown = timeSeconds() + 1.2; } }
    m_velocity = damp(m_velocity, want, 14, dt); if (length(m_velocity) > 1e-3f) v.position += m_velocity * dt; if (hovered && mode != 1 && io.MouseWheel != 0) { f32 step = max(m_focusDistance * .14f, .08f) * io.MouseWheel; v.position += fwd * step; m_focusDistance = max(m_focusDistance - step, .5f); }
}
void Editor::focusSelection() {
    if (app.selection.empty()) return; app.world.updateTransforms(); AABB b; for (Entity e : app.selection) { AABB k = app.renderer->scene().bounds(e); if (!k.valid()) { float3 p = app.world.position(e); k.add(p - float3(.4f)); k.add(p + float3(.4f)); } b.add(k); }
    f32 r = max(length(b.extent()), .05f); m_focusDistance = r / std::sin(radians(app.editView.fov) * .5f) * 1.2f; app.editView.position = b.center() - rotate(app.editView.rotation, {0, 0, -1}) * m_focusDistance;
}

// ---- gizmo ------------------------------------------------------------------------------------------------------------------
static void toColumns(const mat4& m, f32* o) { for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o[c * 4 + r] = m.r[r][c]; }
static mat4 fromColumns(const f32* m) { mat4 o; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o.r[r][c] = m[c * 4 + r]; return o; }
void Editor::gizmo(float2 origin, float2 size) {
    World& w = app.world; auto roots = selectionRoots(); if (m_tool == Tool::Select || roots.empty()) { if (m_gizmoActive) { app.endEdit(); m_gizmoActive = false; } return; }
    if (m_tool == Tool::Scale && scaleBox(roots)) return; m_box.handle = -1; Entity pivot = roots.back(); Transform t; if (!m_gizmoActive) { decomposeTRS(w.matrix(pivot), t.position, t.rotation, t.scale); m_gizmoNow = composeTRS(t.position, t.rotation, m_tool == Tool::Scale ? t.scale : float3(1)); }
    ImGuizmo::SetOrthographic(false); ImGuizmo::SetDrawlist(); ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y); f32 view[16], proj[16] = {}, m[16]; toColumns(m_viewMat, view); const f32 n = .05f, f = 5000; proj[0] = 1 / m_tanX; proj[5] = 1 / m_tanY; proj[10] = -(f + n) / (f - n); proj[11] = -1; proj[14] = -2 * f * n / (f - n); toColumns(m_gizmoNow, m);
    auto op = m_tool == Tool::Move ? ImGuizmo::TRANSLATE : m_tool == Tool::Rotate ? ImGuizmo::ROTATE : ImGuizmo::SCALE; bool snapping = cfg.snap != ImGui::GetIO().KeyCtrl; f32 sv = m_tool == Tool::Move ? cfg.snapMove : m_tool == Tool::Rotate ? cfg.snapRotate : cfg.snapScale, snap[3] = {sv, sv, sv}; ImGuizmo::Enable(!m_flying && !m_boxing);
    bool moved = ImGuizmo::Manipulate(view, proj, op, cfg.worldSpace && m_tool != Tool::Scale ? ImGuizmo::WORLD : ImGuizmo::LOCAL, m, nullptr, snapping ? snap : nullptr), use = ImGuizmo::IsUsing();
    if (use && !m_gizmoActive) { if (m_tool == Tool::Move && ImGui::GetIO().KeyShift) { app.duplicate(roots); roots = selectionRoots(); } /* the copy moves */ m_gizmoActive = true; m_gizmoStart = m_gizmoNow; m_gizmoTargets.clear(); for (Entity e : roots) m_gizmoTargets.push_back({e, w.matrix(e)}); app.beginEdit(m_tool == Tool::Move ? "Move" : m_tool == Tool::Rotate ? "Rotate" : "Scale", roots); }
    if (use && moved) {
        m_gizmoNow = fromColumns(m); mat4 delta = m_gizmoNow * inverseAffine(m_gizmoStart); for (auto& [e, start] : m_gizmoTargets) if (w.valid(e)) {
            mat4 now = delta * start; if (Entity p = w.parent(e); w.valid(p)) now = inverseAffine(w.matrix(p)) * now; Transform k = w.local(e), r; decomposeTRS(now, r.position, r.rotation, r.scale); // only what the tool changes, so nothing drifts
            if (m_tool != Tool::Scale || m_gizmoTargets.size() > 1) k.position = r.position; if (m_tool == Tool::Rotate) k.rotation = r.rotation; if (m_tool == Tool::Scale) k.scale = r.scale; w.setLocal(e, k); w.touch(e); }
    }
    if (!use && m_gizmoActive) { m_gizmoActive = false; app.endEdit(); m_gizmoTargets.clear(); }
}

// ---- picking and placing ----------------------------------------------------------------------------------------------------
void Editor::pick(PickUse u, float2 p, string payload, Json entity) { m_pickUse = u; m_pickPayload = std::move(payload); m_pickEntity = std::move(entity); f32 k = f32(app.viewW) / max(m_viewSize.x, 1.f); app.renderer->requestPick(u32(clamp((p.x - m_viewPos.x) * k, 0.f, f32(app.viewW) - 1)), u32(clamp((p.y - m_viewPos.y) * k, 0.f, f32(app.viewH) - 1))); m_boxStart = p; }
void Editor::pickResult() {
    if (m_pickUse == PickUse::None || !app.renderer->pick().done) return; PickResult r = app.renderer->pick(); PickUse u = std::exchange(m_pickUse, PickUse::None); World& w = app.world; bool hit = w.valid(r.entity);
    if (u == PickUse::Select || u == PickUse::Toggle) { if (hit) m_focusDistance = max(length(r.position - app.editView.position), .3f); if (u == PickUse::Select) app.select(hit ? vector<Entity>{r.entity} : vector<Entity>{}); else if (hit) { auto s = app.selection; auto it = std::find(s.begin(), s.end(), r.entity); if (it != s.end()) s.erase(it); else s.push_back(r.entity); app.select(s); } if (hit) { m_scrollTo = r.entity; m_asset.clear(); } }
    else if (u == PickUse::Place) {
        float3 p = r.position; if (!hit) { View v = app.editView; v.width = app.viewW; v.height = app.viewH; f32 k = f32(app.viewW) / max(m_viewSize.x, 1.f); float3 d = app.renderer->rayDirection(v, (m_boxStart.x - m_viewPos.x) * k, (m_boxStart.y - m_viewPos.y) * k); f32 t = d.y < -.02f ? -v.position.y / d.y : -1; if (t <= 0 || t > 200) t = clamp(m_focusDistance, 2.f, 20.f); p = v.position + d * t; hit = d.y < -.02f; } place(m_pickPayload, m_pickEntity, p, hit); }
    else if (u == PickUse::Material && hit) if (auto* m = w.get<MeshRenderer>(r.entity)) { app.beginEdit("Assign material", {r.entity}); u32 slots = 1; if (auto* a = assets::model(m->model.path); a->state == AssetState::Ready) slots = max(1u, u32(a->materials.size())); m->materials.assign(slots, AssetRef{m_pickPayload}); w.touch(r.entity); app.endEdit(); app.select({r.entity}); }
}
void Editor::place(const string& asset, const Json& entity, float3 p, bool surface) {
    World& w = app.world; app.beginEdit("Add", {}); Entity e; if (!asset.empty()) { e = game::spawn(w, asset, p); if (e && surface && string_view(assets::kindOf(asset)) == "model") if (auto* a = assets::model(asset); a->state == AssetState::Ready && a->data.bounds.valid()) { p.y -= a->data.bounds.lo.y; w.setPosition(e, p); } } else { e = w.loadEntity(entity); w.setPosition(e, p + float3(0, surface ? entity["lift"].f() : 0, 0)); }
    if (e) { string n = w.name(e), base = n; int k = 2; auto taken = [&] { for (Entity x : w.entities()) if (x != e && w.name(x) == n) return true; return false; }; while (taken()) n = base + " " + std::to_string(k++); w.setName(e, n); app.select({e}); m_scrollTo = e; } app.endEdit({e}); m_asset.clear();
}

// ---- the window -------------------------------------------------------------------------------------------------------------
void Editor::statsOverlay(float2 o, float2 s) {
    auto* d = ImGui::GetWindowDrawList(); auto timers = rhi::gpuTimers(); auto& r = app.renderer->stats(); auto& q = app.renderer->scene().stats(); f32 w = px(250), lh = ImGui::GetFontSize() + px(3), y = o.y + px(48), x = o.x + s.x - w - px(12); vector<std::pair<string, f32>> rows; for (auto& t : timers) if (t.depth == 0 && t.ms > .02f) rows.push_back({t.name, f32(t.ms)}); std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.second > b.second; }); if (rows.size() > 9) rows.resize(9);
    u64 used, budget; rhi::memoryUsage(used, budget); vector<std::pair<string, string>> info = {{"Render", format("%ux%u > %ux%u", r.renderW, r.renderH, r.displayW, r.displayH)}, {"Triangles", q.triangles > 1000000 ? format("%.1f M", f64(q.triangles) / 1e6) : format("%.1f K", f64(q.triangles) / 1e3)}, {"Instances / lights", format("%u / %u", q.instances, q.lights)}, {"Video memory", format("%.2f / %.1f GB", f64(used) / 1e9, f64(budget) / 1e9)}, {"CPU / GPU", format("%.1f / %.1f ms", app.cpuMs, rhi::gpuFrameMs())}};
    d->AddRectFilled({x, y}, {x + w, y + lh * f32(rows.size() + info.size()) + px(22)}, rgb(0x141518, 215), px(8)); y += px(8); x += px(10); w -= px(20); auto row = [&](const string& a, const string& b, u32 c) { d->AddText({x, y}, rgb(kDim), a.c_str()); d->AddText({x + w - ImGui::CalcTextSize(b.c_str()).x, y}, rgb(c), b.c_str()); }; for (auto& [a, b] : info) { row(a, b, kText); y += lh; } y += px(6); f32 total = max(f32(rhi::gpuFrameMs()), .1f);
    for (auto& [n, ms] : rows) { d->AddRectFilled({x, y + lh - px(3)}, {x + w * min(ms / total, 1.f), y + lh - px(1)}, rgb(kAccent, 150), px(1)); row(n, format("%.2f", ms), kText); y += lh; }
}
void Editor::viewToolbar(float2 o, float2) {
    ImGui::SetCursorScreenPos({o.x + px(10), o.y + px(10)}); auto* d = ImGui::GetWindowDrawList(); f32 h = ImGui::GetFrameHeight(), bw = h * 1.12f; ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(2), 0)); auto back = [&](f32 n) { ImVec2 p = ImGui::GetCursorScreenPos(); d->AddRectFilled({p.x - px(3), p.y - px(3)}, {p.x + n + px(3), p.y + h + px(3)}, rgb(0x17181B, 225), px(7)); };
    back(bw * 4 + px(6)); struct { Tool t; const char* i; const char* n; } tools[] = {{Tool::Select, icon::Pointer, "Select (Q)"}, {Tool::Move, icon::Move, "Move (W)"}, {Tool::Rotate, icon::Rotate, "Rotate (E)"}, {Tool::Scale, icon::Scale, "Scale (R)"}}; for (auto& t : tools) { if (iconButton(t.i, t.n, m_tool == t.t)) m_tool = t.t; ImGui::SameLine(); }
    ImGui::SetCursorScreenPos({ImGui::GetCursorScreenPos().x + px(12), ImGui::GetCursorScreenPos().y}); string s = m_tool == Tool::Rotate ? format("%g\xc2\xb0", cfg.snapRotate) : format("%g", m_tool == Tool::Scale ? cfg.snapScale : cfg.snapMove); f32 sw = px(52); back(bw * 2 + sw + px(4)); if (iconButton(cfg.worldSpace ? icon::Globe : icon::Cube, cfg.worldSpace ? "World axes (X)" : "Local axes (X)")) cfg.worldSpace = !cfg.worldSpace; ImGui::SameLine(); if (iconButton(icon::Snap, "Snapping, hold Ctrl to invert", cfg.snap)) cfg.snap = !cfg.snap; ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4()); if (ImGui::Button((s + "##snap").c_str(), {sw, 0})) ImGui::OpenPopup("snap"); ImGui::PopStyleColor(); ImGui::SetItemTooltip("Snap distance"); ImGui::PopStyleVar(); if (ImGui::BeginPopup("snap")) { ImGui::SetNextItemWidth(px(110)); ImGui::DragFloat("Move", &cfg.snapMove, .01f, .001f, 100, "%.3g m"); ImGui::SetNextItemWidth(px(110)); ImGui::DragFloat("Rotate", &cfg.snapRotate, .5f, .1f, 180, "%.3g\xc2\xb0"); ImGui::SetNextItemWidth(px(110)); ImGui::DragFloat("Scale", &cfg.snapScale, .01f, .001f, 10, "%.3g"); ImGui::EndPopup(); }
}
void Editor::viewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0)); bool vis = ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove); ImGui::PopStyleVar(); if (!vis) { ImGui::End(); return; } auto& io = ImGui::GetIO(); ImVec2 a = ImGui::GetContentRegionAvail(), p0 = ImGui::GetCursorScreenPos(); float2 size{max(std::floor(a.x), 8.f), max(std::floor(a.y), 8.f)}, origin{p0.x, p0.y}; m_viewPos = origin; m_viewSize = size;
    u32 w = u32(size.x), h = u32(size.y); if (w != m_wantW || h != m_wantH) { m_wantW = w; m_wantH = h; m_sizeStable = 0; } else m_sizeStable++; if (!app.viewW || (m_sizeStable >= 5 && !ImGui::IsMouseDown(0))) { app.viewW = w; app.viewH = h; } app.viewOrigin = origin; const bool playing = app.simulating();
    const bool boxing = m_tool == Tool::Scale; const bool onGizmo = !playing && m_tool != Tool::Select && !app.selection.empty() && (boxing ? m_box.handle >= 0 : ImGuizmo::IsOver() || ImGuizmo::IsUsing()); ImGui::SetNextItemAllowOverlap(); if (onGizmo) ImGui::Dummy({size.x, size.y}); /* ImGuizmo only reacts when no item has the mouse */ else ImGui::InvisibleButton("##view", {size.x, size.y}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle); bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem), clicked = ImGui::IsItemClicked(0); m_viewHovered = hovered; auto* d = ImGui::GetWindowDrawList();
    if (ImGui::BeginDragDropTarget()) { if (auto* pl = ImGui::AcceptDragDropPayload("ASSET")) { string path(static_cast<const char*>(pl->Data), pl->DataSize); string k = fs::extension(path) == ".prefab" ? "model" : assets::kindOf(path); if (k == "model") pick(PickUse::Place, {io.MousePos.x, io.MousePos.y}, path); else if (k == "material") pick(PickUse::Material, {io.MousePos.x, io.MousePos.y}, path); else if (k == "scene") guard([this, path] { openSceneDialog(path); }); } ImGui::EndDragDropTarget(); }
    if (auto* t = app.renderer->output(); t && *t) d->AddImage(gui::texture(*t, t->width != w || t->height != h, true), iv(origin), iv(origin + size));
    View v = playing ? app.cameraView() : app.editView; m_tanY = std::tan(radians(v.fov) / 2); m_tanX = m_tanY * size.x / size.y; m_viewMat = inverseAffine(composeTRS(v.position, v.rotation, {1, 1, 1})); d->PushClipRect(iv(origin), iv(origin + size), true);
    if (playing) {
        ui::replay(d, origin, 1); if (clicked) { app.gameFocus = true; if (m_relock) { input::lockCursor(true); m_relock = false; } } d->AddRect(iv(origin), iv(origin + size), rgb(app.gameFocus ? kAccent : kDim), 0, px(2)); if (!app.gameFocus) { const char* s = "Click to continue playing"; ImVec2 t = ImGui::CalcTextSize(s); ImVec2 c{origin.x + (size.x - t.x) / 2, origin.y + size.y - px(44)}; d->AddRectFilled({c.x - px(12), c.y - px(6)}, {c.x + t.x + px(12), c.y + t.y + px(6)}, rgb(0x141518, 215), px(7)); d->AddText(c, rgb(kText), s); }
    } else {
        cameraControl(hovered && !(onGizmo && boxing && ImGui::GetIO().KeyAlt), size); View e = app.editView; m_viewMat = inverseAffine(composeTRS(e.position, e.rotation, {1, 1, 1})); overlays(origin, size); gizmo(origin, size); bool over = m_tool != Tool::Select && !app.selection.empty() && (boxing ? m_box.handle >= 0 : ImGuizmo::IsOver() || ImGuizmo::IsUsing()); float2 mouse{io.MousePos.x, io.MousePos.y};
        if (clicked && !over && !io.KeyAlt && !m_flying) { m_boxing = true; m_boxStart = mouse; }
        if (m_boxing) { bool big = length(mouse - m_boxStart) > px(5); float2 lo{min(mouse.x, m_boxStart.x), min(mouse.y, m_boxStart.y)}, hi{max(mouse.x, m_boxStart.x), max(mouse.y, m_boxStart.y)}; if (big) { d->AddRectFilled(iv(lo), iv(hi), rgb(kAccent, 30)); d->AddRect(iv(lo), iv(hi), rgb(kAccent, 200)); }
            if (!ImGui::IsMouseDown(0)) { m_boxing = false; bool add = io.KeyCtrl || io.KeyShift; if (big) { vector<Entity> s = add ? app.selection : vector<Entity>{}; for (Entity x : app.world.entities()) { float2 q; AABB b = app.renderer->scene().bounds(x); float3 c = b.valid() && app.world.has<MeshRenderer>(x) ? b.center() : app.world.position(x); if (app.world.has<Environment>(x) || (b.valid() && !app.world.has<MeshRenderer>(x)) || !app.world.visible(x) || !toScreen(c, q)) continue; if (q.x >= lo.x && q.y >= lo.y && q.x <= hi.x && q.y <= hi.y && std::find(s.begin(), s.end(), x) == s.end()) s.push_back(x); } app.select(s); }
                else { Entity hit; if (cfg.icons) for (Entity x : app.world.entities()) { float2 q; if (!app.world.has<MeshRenderer>(x) && !app.world.has<Environment>(x) && (app.world.has<Light>(x) || app.world.has<Camera>(x) || app.world.has<AudioSource>(x)) && toScreen(app.world.position(x), q) && length(q - mouse) < px(14)) hit = x; } if (hit) { if (add) { auto s = app.selection; if (auto it = std::find(s.begin(), s.end(), hit); it != s.end()) s.erase(it); else s.push_back(hit); app.select(s); } else app.select({hit}); m_scrollTo = hit; m_asset.clear(); } else pick(add ? PickUse::Toggle : PickUse::Select, mouse); } } }
        viewToolbar(origin, size);
    }
    if (cfg.stats) statsOverlay(origin, size); if (timeSeconds() < m_speedShown) { string s = format("Camera speed %.2g m/s", cfg.cameraSpeed); ImVec2 t = ImGui::CalcTextSize(s.c_str()), c{origin.x + (size.x - t.x) / 2, origin.y + px(18)}; d->AddRectFilled({c.x - px(12), c.y - px(6)}, {c.x + t.x + px(12), c.y + t.y + px(6)}, rgb(0x141518, 215), px(7)); d->AddText(c, rgb(kText), s.c_str()); }
    if (app.renderer->settings.referenceMode) { string s = format("Reference path tracer  %u samples", app.renderer->stats().referenceSamples); d->AddText({origin.x + px(14), origin.y + size.y - px(28)}, rgb(kText), s.c_str()); }
    d->PopClipRect(); ImGui::End();
}
} // namespace core::editor
