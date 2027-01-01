// What somebody sees while something takes longer: the build of a game, a project that opens, a game that starts.
#include "app/app.h"
#include "assets/assets.h"
#include "base/jobs.h"
#include "ui/imgui_layer.h"
#include <windows.h>
#include <atomic>
#include <thread>

namespace core {
static ImU32 grey(int v, f32 a) { return IM_COL32(v, v, v + v / 20, int(a * 255)); }
// A dark cover over the whole window with a title, the current step and a bar
static void draw(ImVec2 z, const string& title, const string& what, f32 part, f32 alpha, bool card, ImU32 accent) {
    auto* d = ImGui::GetForegroundDrawList(); const f32 k = gui::g_scale; if (card) d->AddRectFilled({0, 0}, z, grey(11, .72f * alpha)); else d->AddRectFilled({0, 0}, z, grey(12, alpha)); const f32 w = min(card ? 460 * k : z.x * .34f, z.x - 80 * k), h = card ? 126 * k : 90 * k, x = (z.x - w) / 2, y = card ? (z.y - h) / 2 : z.y * .72f, pad = card ? 24 * k : 0;
    if (card) { d->AddRectFilled({x + 2 * k, y + 5 * k}, {x + w + 2 * k, y + h + 5 * k}, IM_COL32(0, 0, 0, int(70 * alpha)), 10 * k); d->AddRectFilled({x, y}, {x + w, y + h}, grey(30, alpha), 10 * k); d->AddRect({x, y}, {x + w, y + h}, grey(56, alpha), 10 * k); }
    const f32 big = card ? 20 * k : 30 * k, small_ = 15 * k; const ImVec2 a{x + pad, y + pad * .8f}, b{x + w - pad, a.y}; d->AddText(gui::font(1), big, a, grey(238, alpha), title.c_str()); const string percent = std::to_string(int(saturate(part) * 100)) + " %"; const ImVec2 n = gui::font(1)->CalcTextSizeA(big, FLT_MAX, 0, percent.c_str()); d->AddText(gui::font(1), big, {b.x - n.x, a.y}, grey(170, alpha), percent.c_str());
    const f32 by = a.y + big + 14 * k, bh = 6 * k; d->AddRectFilled({a.x, by}, {b.x, by + bh}, grey(card ? 52 : 44, alpha), bh / 2); const f32 at = max((b.x - a.x) * saturate(part), bh); d->AddRectFilled({a.x, by}, {a.x + at, by + bh}, (accent & 0xFFFFFF) | ImU32(alpha * 255) << 24, bh / 2);
    if (!what.empty()) { string s = what; const ImVec4 clip{a.x, by, b.x, by + 60 * k}; d->AddText(gui::font(0), small_, {a.x, by + bh + 11 * k}, grey(140, alpha), s.c_str(), nullptr, 0, &clip); }
}
// For work that keeps the program busy: draws a picture of its own in between, at most 30 times a second
bool App::report(const string& title, const string& what, f32 part) {
    if (onReport) onReport(title, what, part); if (!window || rhi::insideFrame() || desc.headless) return !busy.stop; static f64 last = 0; const f64 now = timeSeconds(); if (now - last < 1 / 30. && title == busy.title) return !busy.stop; busy.title = title; busy.what = what; busy.part = part; busy.on = true;
    if (!window->pump()) quitRequested = busy.stop = true; if (window->minimized()) return !busy.stop; rhi::resizeSwapchain(window->width(), window->height()); gui::newFrame(window->width(), window->height(), f32(min(now - last, .1))); last = now; const ImVec2 z{f32(window->width()), f32(window->height())};
    if (onUi && !m_switching) onUi(); /* the editor stays visible and shows it itself */ else { ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, z, desc.editor ? IM_COL32(20, 21, 24, 255) : IM_COL32(12, 12, 12, 255)); draw(z, title, what, part, 1, desc.editor, accent); } gui::endFrame();
    rhi::Cmd& c = rhi::beginFrame(); if (auto* b = rhi::backbuffer()) gui::render(c, *b, true); rhi::endFrame(); m_last = timeSeconds(); return !busy.stop;
}
bool App::compile(const string& title, f32 from, f32 to) { // the game code, on another thread
    std::atomic<int> state{0}; std::thread work([&] { state = game.build(project.dir) ? 1 : 2; }); const f64 t0 = timeSeconds(); while (!state) { if (const f64 t = timeSeconds() - t0; t > .25) report(title, "Compiling the game code", from + (to - from) * f32(1 - std::exp(-t / 5))); Sleep(3); } work.join(); return state == 1;
}
// For what loads in the background: how much of it is there, and what is still missing
bool App::loading(f32& part, string& what) {
    const u32 files = assets::pending(), accel = renderer->scene().accelLeft(), left = files + accel + (streaming->busy() ? 1 : 0); if (!left) { m_loadMost = 0; part = 1; return false; } m_loadMost = max(m_loadMost, left); part = 1 - f32(left) / f32(m_loadMost + 1);
    what = files ? std::to_string(files) + (files == 1 ? " file" : " files") : accel ? "ray tracing data" : "parts of the world"; return true;
}
void App::loadingCover(bool start) { jobs::hurry(start); if (start) { m_cover = 1; m_covered = true; } else { m_covered = false; m_coverEnd = timeSeconds(); m_coverQuiet = 0; } }
void App::drawCover(f32 dt) { if (m_cover <= 0) return; f32 part; string what; const bool busy = loading(part, what); m_coverQuiet = busy ? 0 : m_coverQuiet + 1; m_coverPart = max(m_coverPart, busy ? part * .96f : m_covered ? 0.f : 1.f); /* what the start of the game asks for comes along, but nobody waits for ever */ if (!m_covered && (m_coverQuiet > 3 || m_cover < 1 || timeSeconds() - m_coverEnd > 5)) m_cover = max(m_cover - min(dt, .05f) * 2.5f, 0.f); draw({f32(viewW), f32(viewH)}, project.name, "", m_coverPart, m_cover, false, accent); }
// A level that is opened for the first time: nobody should think that the program hangs
void App::drawLight() {
    f32 part; if (desc.headless || m_cover > 0 || !hasProject() || !renderer->learning(part)) return; auto* d = ImGui::GetForegroundDrawList(); const f32 k = gui::g_scale, w = 330 * k, h = 58 * k, x = viewOrigin.x + (f32(viewW) - w) / 2, y = viewOrigin.y + f32(viewH) * .86f - h; if (viewW < w || viewH < h * 3) return;
    d->AddRectFilled({x, y}, {x + w, y + h}, grey(24, .94f), 9 * k); d->AddRect({x, y}, {x + w, y + h}, grey(56, .94f), 9 * k); d->AddText(gui::font(0), 15 * k, {x + 16 * k, y + 13 * k}, grey(225, 1), "Working out the light, only the first time"); const f32 a = x + 16 * k, b = x + w - 16 * k, by = y + 39 * k, bh = 5 * k; d->AddRectFilled({a, by}, {b, by + bh}, grey(52, 1), bh / 2); d->AddRectFilled({a, by}, {a + max((b - a) * part, bh), by + bh}, accent, bh / 2);
}
} // namespace core
