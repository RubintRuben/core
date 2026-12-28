#include "ui/ui.h"
#include "ui/imgui_layer.h"
#include "platform/platform.h"
#include "assets/assets.h"

namespace core::ui {
namespace {
enum Kind : u8 { Text, Rect, Frame, Line, Circle, Picture }; struct Item { Kind kind; float2 a, b; float4 color; f32 x, y; bool bold, shadow; Align align; string text; };
struct { vector<Item> items; float2 px{1920, 1080}, mouse; f32 scale = 1; mat4 vp; } s;
ImU32 col(float4 c) { return ImGui::ColorConvertFloat4ToU32({c.x, c.y, c.z, c.w}); }
}
static void beginNav(); void begin(float2 px, float2 mouse, const mat4& vp) { s.items.clear(); s.px = px; s.scale = max(px.y, 1.f) / 1080; s.mouse = mouse * (1 / s.scale); s.vp = vp; beginNav(); }
float2 screen() { return s.px * (1 / s.scale); } float2 at(f32 x, f32 y, float2 o) { float2 q = screen(); return {q.x * x + o.x, q.y * y + o.y}; } float2 mouse() { return s.mouse; }
void text(float2 p, string_view t, const Style& st) { s.items.push_back({Text, p, {}, st.color, st.size, 0, st.bold, st.shadow, st.align, string(t)}); }
float2 textSize(string_view t, f32 size, bool bold) { ImVec2 v = gui::font(bold)->CalcTextSizeA(size, FLT_MAX, 0, t.data(), t.data() + t.size()); return {v.x, v.y}; }
void rect(float2 p, float2 z, float4 c, f32 r) { s.items.push_back({Rect, p, z, c, r, 0, false, false, Align::Left, {}}); } void frame(float2 p, float2 z, float4 c, f32 t, f32 r) { s.items.push_back({Frame, p, z, c, r, t, false, false, Align::Left, {}}); }
void line(float2 a, float2 b, float4 c, f32 t) { s.items.push_back({Line, a, b, c, t, 0, false, false, Align::Left, {}}); } void circle(float2 m, f32 r, float4 c, f32 t) { s.items.push_back({Circle, m, {}, c, r, t, false, false, Align::Left, {}}); }
void image(string_view p, float2 a, float2 z, float4 c) { s.items.push_back({Picture, a, z, c, 0, 0, false, false, Align::Left, string(p)}); }
void bar(float2 p, float2 z, f32 v, float4 c, float4 bg) { f32 r = z.y * .5f; rect(p, z, bg, r); v = saturate(v); if (v > 0) rect(p + float2(2, 2), {max((z.x - 4) * v, z.y - 4), z.y - 4}, c, r - 2); }
bool hovered(float2 p, float2 z) { return s.mouse.x >= p.x && s.mouse.y >= p.y && s.mouse.x < p.x + z.x && s.mouse.y < p.y + z.y; }
// ---- focus for keyboard and gamepad: every widget of the last frame is known by its place
static struct { vector<std::pair<float2, float2>> now, last; float2 at{-1, -1}, mouse; bool keys = false; float2 way; f64 next = 0; bool accept = false; } nav;
static void noteClick();
static void beginNav() {
    noteClick(); if (writing()) { nav.last = std::move(nav.now); nav.now.clear(); nav.way = {}; nav.accept = false; return; }
    nav.last = std::move(nav.now); nav.now.clear(); if (length(s.mouse - nav.mouse) > 3) nav.keys = false, nav.mouse = s.mouse; const auto& g = input::gamepad(); float2 d; if (input::down(Key::Right) || input::down(PadButton::Right) || g.left.x > .6f) d.x = 1; else if (input::down(Key::Left) || input::down(PadButton::Left) || g.left.x < -.6f) d.x = -1; else if (input::down(Key::Down) || input::down(PadButton::Down) || g.left.y < -.6f) d.y = 1; else if (input::down(Key::Up) || input::down(PadButton::Up) || g.left.y > .6f) d.y = -1;
    nav.accept = nav.keys && (input::pressed(Key::Enter) || input::pressed(PadButton::A)); nav.way = {}; const f64 t = timeSeconds(); if (d == float2()) { nav.next = 0; return; } if (t < nav.next) return; nav.next = t + (nav.next == 0 ? .4 : .12); if (nav.last.empty()) return; if (!nav.keys) { nav.keys = true; nav.mouse = s.mouse; } nav.way = d;
    auto mid = [](auto& r) { return r.first + r.second * .5f; }; const std::pair<float2, float2>* cur = nullptr; for (auto& r : nav.last) if (r.first == nav.at) cur = &r; if (!cur) { nav.at = nav.last[0].first; nav.way = {}; return; } const float2 c = mid(*cur); f32 best = 1e9f; float2 to = nav.at; for (auto& r : nav.last) { const float2 o = mid(r) - c; const f32 along = dot(o, d), side = std::fabs(o.x * d.y) + std::fabs(o.y * d.x); if (along < 4 || (d.x != 0 && std::fabs(o.y) > (cur->second.y + r.second.y) * .25f)) continue; /* left and right only reach what is beside it, they also change values */ const f32 k = along + side * 2; if (k < best) best = k, to = r.first; } if (!(to == nav.at)) { nav.at = to; nav.way = {}; }
}
static struct { float2 at{-1, -1}; f32 caret = 0; bool on = false; } pen; static float2 s_down{-1, -1}; // the field that is being written into; where the button went down
static bool clicked(float2 p, float2 z) { return input::released(Key::MouseLeft) && hovered(p, z) && s_down.x >= p.x && s_down.y >= p.y && s_down.x < p.x + z.x && s_down.y < p.y + z.y; } // pressed and let go on the same thing
static bool focus(float2 p, float2 z, bool on) { if (on) nav.now.push_back({p, z}); return on && (nav.keys ? p == nav.at : hovered(p, z)); }
static void plate(float2 p, float2 z, bool h, bool d, bool on) { rect(p, z, d ? float4(.16f, .42f, .86f, .95f) : h ? float4(.24f, .52f, .98f, .95f) : float4(.09f, .10f, .13f, on ? .82f : .45f), 10); frame(p, z, {1, 1, 1, h ? .35f : .12f}, 1.5f, 10); }
bool button(string_view l, float2 p, float2 z, bool on) {
    bool h = focus(p, z, on), d = h && !nav.keys && input::down(Key::MouseLeft); plate(p, z, h, d, on); f32 size = min(z.y * .48f, 34.f); text(p + float2(z.x * .5f, (z.y - size * 1.33f) * .5f), l, {{1, 1, 1, on ? 1.f : .4f}, size, Align::Center, true, false}); return h && (nav.keys ? nav.accept : clicked(p, z)); }
static void noteClick() { if (input::pressed(Key::MouseLeft)) s_down = s.mouse; } bool writing() { return pen.on; }
static f32 label(string_view l, float2 p, float2 z, string_view v) { const f32 size = min(z.y * .42f, 30.f), y = (z.y - size * 1.33f) * .5f; text(p + float2(22, y), l, {{1, 1, 1, 1}, size, Align::Left, true, false}); if (!v.empty()) text(p + float2(z.x - 26, y), v, {{1, 1, 1, .9f}, size, Align::Right, false, false}); return size; }
bool field(string_view l, float2 p, float2 z, string& v, size_t longest) {
    const bool h = focus(p, z, true), mine = pen.on && pen.at == p; plate(p, z, false, false, true); if (h || mine) frame(p, z, {.35f, .62f, 1, mine ? 1.f : .6f}, 2, 10); label(l, p, z, ""); const f32 w = z.x * .55f, size = min(z.y * .42f, 30.f); const float2 q{p.x + z.x - w - 14, p.y + 9}; rect(q, {w, z.y - 18}, {0, 0, 0, .45f}, 6); bool changed = false;
    if (!pen.on && h && (nav.keys ? nav.accept : clicked(p, z))) { pen.on = true; pen.at = p; pen.caret = 0; } else if (mine) {
        size_t n = 0; for (char c : v) n += (u8(c) & 0xC0) != 0x80; for (char c : input::typed()) { n += (u8(c) & 0xC0) != 0x80; if (n > longest) break; v += c; changed = true; } if (input::repeated(Key::Backspace) && !v.empty()) { while (v.size() > 1 && (u8(v.back()) & 0xC0) == 0x80) v.pop_back(); v.pop_back(); changed = true; }
        if (input::pressed(Key::Enter) || input::pressed(Key::Escape) || (input::pressed(Key::MouseLeft) && !hovered(p, z))) pen.on = false; }
    string shown = v; while (shown.size() > 1 && textSize(shown, size).x > w - 24) { shown.erase(0, 1); while (!shown.empty() && (u8(shown[0]) & 0xC0) == 0x80) shown.erase(0, 1); } const f32 y = p.y + (z.y - size * 1.33f) * .5f; text({q.x + 12, y}, shown, {{1, 1, 1, .95f}, size, Align::Left, false, false}); if (pen.on && pen.at == p && std::fmod(timeSeconds(), 1.0) < .55f) rect({q.x + 13 + textSize(shown, size).x, y + 3}, {2, size * 1.1f}, {1, 1, 1, .9f}); return changed; }
bool toggle(string_view l, float2 p, float2 z, bool& v) {
    const bool h = focus(p, z, true); plate(p, z, h, false, true); label(l, p, z, ""); const float2 q{p.x + z.x - 82, p.y + z.y * .5f - 15}; rect(q, {56, 30}, v ? float4(.35f, .85f, .5f, 1) : float4(.35f, .37f, .42f, 1), 15); circle(q + float2(v ? 41.f : 15.f, 15), 11, {1, 1, 1, 1}); const bool c = h && (nav.keys ? nav.accept || nav.way.x != 0 : clicked(p, z)); if (c) v = !v; return c; }
bool slider(string_view l, float2 p, float2 z, f32& v, f32 lo, f32 hi, f32 step, string_view shown) {
    static float2 held{-1, -1}; const bool h = focus(p, z, true); plate(p, z, false, false, true); if (h) frame(p, z, {.35f, .62f, 1, .9f}, 2, 10); const f32 w = z.x * .42f; const float2 q{p.x + z.x - w - 96, p.y + z.y * .5f - 5}; if (h && input::pressed(Key::MouseLeft)) held = p; if (!input::down(Key::MouseLeft)) held = {-1, -1}; const f32 old = v;
    if (held == p) v = lerp(lo, hi, saturate((s.mouse.x - q.x) / w)); else if (h && nav.keys && nav.way.x != 0) v += nav.way.x * (step > 0 ? step : (hi - lo) * .05f); if (step > 0) v = lo + std::round((v - lo) / step) * step; v = clamp(v, lo, hi); const f32 k = saturate((v - lo) / max(hi - lo, 1e-6f)); rect(q, {w, 10}, {.3f, .32f, .37f, 1}, 5); rect(q, {max(w * k, 10.f), 10}, {.35f, .62f, 1, 1}, 5); circle(q + float2(w * k, 5), 12, {1, 1, 1, 1});
    char b[32]; if (lo == 0 && hi == 1) snprintf(b, sizeof b, "%d%%", int(v * 100 + .5f)); else snprintf(b, sizeof b, step >= 1 ? "%.0f" : "%.2f", v); label(l, p, z, shown.empty() ? string_view(b) : shown); return v != old; }
bool tabs(float2 p, float2 z, i32& v, const vector<string>& o) {
    const f32 w = z.x / f32(max<size_t>(o.size(), 1)); const i32 old = v; for (i32 i = 0; i < i32(o.size()); i++) { const float2 q{p.x + w * i, p.y}, k{w - 8, z.y}; const bool h = focus(q, k, true), on = i == v; rect(q, k, on ? float4(.24f, .52f, .98f, .95f) : h ? float4(1, 1, 1, .12f) : float4(1, 1, 1, .05f), 10); if (h && nav.keys) frame(q, k, {1, 1, 1, .6f}, 2, 10); const f32 size = min(z.y * .46f, 32.f); text(q + float2(k.x * .5f, (z.y - size * 1.33f) * .5f), o[i], {{1, 1, 1, on || h ? 1.f : .7f}, size, Align::Center, on, false}); if (h && (nav.keys ? nav.accept : clicked(q, k))) v = i; } return v != old; }
bool choice(string_view l, float2 p, float2 z, i32& v, const vector<string>& o) {
    const bool h = focus(p, z, true); plate(p, z, false, false, true); if (h) frame(p, z, {.35f, .62f, 1, .9f}, 2, 10); const i32 n = i32(o.size()); if (!n) return false; v = clamp(v, 0, n - 1); label(l, p, z, ""); const f32 w = z.x * .42f, x0 = p.x + z.x - w - 20, size = min(z.y * .42f, 30.f), y = p.y + (z.y - size * 1.33f) * .5f; text({x0 + w * .5f, y}, o[v], {{1, 1, 1, .95f}, size, Align::Center, false, false}); auto arrow = [&](f32 x, f32 d, bool lit) { const f32 m = p.y + z.y * .5f; const float4 c{1, 1, 1, lit ? 1.f : .5f}; line({x - 5 * d, m - 9}, {x + 5 * d, m}, c, 3); line({x + 5 * d, m}, {x - 5 * d, m + 9}, c, 3); };
    const float2 L{x0, p.y}, R{x0 + w - 44, p.y}, a{44, z.y}; arrow(x0 + 22, -1, hovered(L, a)); arrow(x0 + w - 22, 1, hovered(R, a)); i32 d = 0; if (h) { if (nav.keys) d = nav.accept ? 1 : i32(nav.way.x); else if (clicked(p, z)) d = hovered(L, a) ? -1 : 1; } if (d) v = (v + d + n) % n; return d != 0; }
f32 paragraph(string_view t, float2 p, f32 width, const Style& st) {
    const f32 h = st.size * 1.3f; f32 y = p.y; string row; auto flush = [&] { text({p.x, y}, row, st); y += h; row.clear(); }; size_t i = 0; while (i < t.size()) { if (t[i] == '\n') { flush(); i++; continue; } size_t e = t.find_first_of(" \n", i); if (e == string_view::npos) e = t.size(); const string word(t.substr(i, e - i)), with = row.empty() ? word : row + " " + word; if (!row.empty() && textSize(with, st.size, st.bold).x > width) { flush(); row = word; } else row = with; i = e < t.size() && t[e] == ' ' ? e + 1 : e; } if (!row.empty()) flush(); return y - p.y; }
bool project(float3 w, float2& o) { float4 c = s.vp * float4(w, 1); if (c.w <= 1e-4f) return false; float2 q = screen(); o = {(c.x / c.w * .5f + .5f) * q.x, (.5f - c.y / c.w * .5f) * q.y}; return true; }
void replay(void* list, float2 org, f32) {
    auto* dl = static_cast<ImDrawList*>(list); const f32 k = s.scale; auto P = [&](float2 v) { return ImVec2(org.x + v.x * k, org.y + v.y * k); };
    for (auto& i : s.items) switch (i.kind) {
    case Text: { ImFont* f = gui::font(i.bold); f32 z = max(i.x * k, 1.f); ImVec2 p = P(i.a); if (i.align != Align::Left) { f32 w = f->CalcTextSizeA(z, FLT_MAX, 0, i.text.c_str()).x; p.x -= i.align == Align::Center ? w * .5f : w; } p.x = std::floor(p.x); p.y = std::floor(p.y); if (i.shadow) dl->AddText(f, z, {p.x + max(1.f, z * .05f), p.y + max(1.f, z * .05f)}, col({0, 0, 0, i.color.w * .6f}), i.text.c_str()); dl->AddText(f, z, p, col(i.color), i.text.c_str()); break; }
    case Rect: dl->AddRectFilled(P(i.a), P(i.a + i.b), col(i.color), i.x * k); break; case Frame: dl->AddRect(P(i.a), P(i.a + i.b), col(i.color), i.x * k, i.y * k); break; case Line: dl->AddLine(P(i.a), P(i.b), col(i.color), i.x * k); break; case Circle: if (i.y > 0) dl->AddCircle(P(i.a), i.x * k, col(i.color), 0, i.y * k); else dl->AddCircleFilled(P(i.a), i.x * k, col(i.color)); break;
    case Picture: { auto* t = assets::texture(i.text, TextureUsage::Color); if (t->state == AssetState::Ready) dl->AddImage(gui::texture(t->tex, true), P(i.a), P(i.a + i.b), {0, 0}, {1, 1}, col(i.color)); break; } }
}
} // namespace core::ui
