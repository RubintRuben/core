// Core Engine - saved games, options of the player, translations and the settings menu.
#include "app/app.h"
#include "app/game.h"
#include "base/file.h"
#include "base/jobs.h"
#include "render/dlss.h"
#include "render/fsr.h"
#include "scene/streaming.h"
#include "scene/terrain.h"
#include "ui/ui.h"
#include <ctime>
#include <thread>

namespace core {
namespace {
std::atomic<int> s_writing{0}; Json s_data; struct Loading { std::atomic<bool> done{false}; string name, error; Json file, entities; }; std::shared_ptr<Loading> s_loading;
Json s_options = Json::object(); f64 s_optionsChanged = 0; bool s_persist = false; Json s_words; string s_language;
string dir() { string n; for (char c : app()->project.name) n += strchr("<>:\"/\\|?*", c) ? '_' : c; return fs::documentsDir() + "/My Games/" + n; }
string saveFile(string_view n) { string s; for (char c : n) s += strchr("<>:\"/\\|?*", c) ? '_' : c; return dir() + "/saves/" + s + ".save"; }
}
namespace game {
bool saveGame(string_view name, const Json& data) {
    App& a = *app(); if (!a.simulating() || a.scenePath.empty()) { CORE_WARN("a game can only be saved while it runs, in a scene that has a file"); return false; } World& w = a.world; auto now = std::make_shared<Json>(w.save()); auto parts = std::make_shared<Streaming::State>(a.streaming->collect(w)); auto ground = terrain::changes(); if (!data.isNull()) s_data = data;
    Json v = Json::array(); w.each<RigidBody>([&](Entity e, RigidBody& b) { if (b.motion != 2) return; const float3 l = a.physics->velocity(e), r = a.physics->angularVelocity(e); if (lengthSq(l) + lengthSq(r) < 1e-4f) return; Json k = Json::array(); k.push(w.stableId(e)); k.push(l); k.push(r); v.push(std::move(k)); });
    Json head = Json::object(); head.set("core", i32(kEngineVersion)).set("name", name).set("date", i64(::time(nullptr))).set("scene", a.scenePath).set("time", a.gameTime).set("next", w.nextId()); if (!s_data.isNull()) head.set("data", s_data); if (v.size()) head.set("moving", std::move(v)); const string path = saveFile(name); fs::createDirectories(fs::parent(path)); s_writing++;
    jobs::background([=]() mutable { head.set("world", scenes::diff(scenes::canonical(scenes::read(head["scene"].str())), (*now)["entities"])); Json p = Streaming::finish(std::move(*parts)); if (p.size()) head.set("parts", std::move(p)); Json t = ground(); if (t.size()) head.set("terrain", std::move(t)); if (!fs::writeText(path, head.dump(false))) CORE_ERROR("cannot write %s", path.c_str()); s_writing--; }); return true;
}
bool saving() { return s_writing > 0; } bool loading() { return s_loading != nullptr || app()->streaming->busy() || assets::pending() > 0; } const Json& saveData() { return s_data; } void setSaveData(Json d) { s_data = std::move(d); }
bool loadGame(string_view name) {
    const string path = saveFile(name); if (!fs::exists(path) && !s_writing) { CORE_WARN("no saved game '%s'", string(name).c_str()); return false; } auto l = std::make_shared<Loading>(); l->name = name; s_loading = l;
    jobs::background([l, path] { while (s_writing > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1)); l->file = Json::load(path, &l->error); if (l->file.isObject()) { l->entities = scenes::patch(scenes::canonical(scenes::read(l->file["scene"].str())), l->file["world"]); if (!l->entities.size()) l->error = "it is empty"; } else if (l->error.empty()) l->error = "cannot be read"; l->done = true; }); return true;
}
Json saves() { Json r = Json::array(); auto l = fs::list(dir() + "/saves"); std::sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.mtime > b.mtime; }); for (auto& f : l) if (fs::extension(f.name) == ".save") { const Json j = Json::load(f.path); if (!j.isObject()) continue; Json k = Json::object(); for (const char* q : {"name", "date", "scene", "time", "data"}) if (j.has(q)) k.set(q, j[q]); r.push(std::move(k)); } return r; }
bool deleteSave(string_view name) { return fs::exists(saveFile(name)) && fs::recycle(saveFile(name)); }

// ---- options -----------------------------------------------------------------------------------------------------------
static void applyOption(const string& k, const Json& v) {
    App& a = *app(); if (k == "fullscreen") { if (a.window && !a.desc.editor) a.window->setFullscreen(v.b()); } else if (k == "vsync") rhi::setVsync(v.b()); else if (k == "render") componentFromJson(renderSettingsType(), &a.renderer->settings, v); else if (k == "textures") assets::limitTextures(v.u()); else if (k == "tracedSound") a.audio->setTraced(v.b(true)); else if (k == "volume") { for (size_t i = 0; i < v.size(); i++) a.audio->setVolume(v.keys()[i], v.items()[i].f(1)); }
    else if (k == "input") { for (size_t i = 0; i < v.size(); i++) input::bind(v.keys()[i], v.items()[i].str()); } else if (k == "language") { s_language = v.str(); s_words = Json::load(assets::sourcePath("lang/" + s_language + ".json")); if (!s_words.isObject()) CORE_WARN("no translation lang/%s.json", s_language.c_str()); }
}
const Json& option(string_view k) { return static_cast<const Json&>(s_options)[k]; }
void setOption(string_view k, const Json& v) { if (v.isObject()) { Json m = s_options[k].isObject() ? s_options[k] : Json::object(); for (size_t i = 0; i < v.size(); i++) m.set(v.keys()[i], v.items()[i]); s_options.set(k, m); } else s_options.set(k, v); applyOption(string(k), v); s_optionsChanged = timeSeconds(); }
const string& tr(const string& key) { const Json* w = s_words.isObject() ? s_words.find(key) : nullptr; return w && w->isString() ? w->str() : key; } const string& language() { return s_language; }
} // namespace game

// The first time a finished game runs on a computer it measures for a few seconds and takes off what this graphics card cannot do at 60 pictures per second.
// It never does so again, and not at all once the player has chosen something; "Choose automatically" in the settings starts it anew.
static void tune(App& a) {
    static f64 from = 0, sum = 0; static i32 n = 0, steps = 0; if (!s_persist || !a.desc.packaged || s_options["tuned"].b() || !a.simulating()) { from = 0; steps = 0; return; } const f64 t = timeSeconds(); if (from == 0 || game::loading() || (a.window && !a.window->focused())) from = t + 3; if (t < from) { sum = n = 0; return; }
    sum += rhi::gpuFrameMs(); if (++n < 45) return; const f32 ms = f32(sum / n); const RenderSettings& s = a.renderer->settings; auto set = [](const char* k, i32 v) { game::setOption("render", Json::object().set(k, v)); }; from = t + 2; if (!s_options.has("textures") && rhi::caps().vram < 5ull << 30) game::setOption("textures", 1024u); bool more = ms > 16.4f && ++steps < 8;
    if (more) { const bool rays = s.lighting == 0 && rhi::caps().raytracing; if (rays && s.rays != 2) set("rays", 2); else if (rays && s.quality < 3 && ms < 24) set("quality", 3); else if (rays) set("lighting", 1); else if (s.quality < 3) set("quality", 3); else if (s.shadowQuality > 0) set("shadowQuality", 0); else if (s.quality < 4) set("quality", 4); else more = false; }
    if (!more) game::setOption("tuned", true); CORE_INFO("first start: %.1f ms, %s", ms, more ? "looking for something faster" : "this is what it stays with");
}

void App::startServices() { // after a project was opened
    s_data = {}; s_loading = nullptr; s_words = {}; s_language.clear(); s_options = Json::object(); input::unbind(); for (size_t i = 0; i < project.input.size(); i++) input::bind(project.input.keys()[i], project.input.items()[i].str()); s_persist = !desc.editor && !desc.headless; if (!s_persist) return; Json j = Json::load(dir() + "/options.json");
    if (j["render"].isObject()) { // only what the player chose differently is kept: a newer version of the game or the engine may bring better settings. Before format 2 everything was written, with half of the rays as the default
        const Json own = componentToJson(renderSettingsType(), &project.render, false, false), was = j["render"]; Json kept = Json::object(); for (size_t i = 0; i < was.size(); i++) { const string& k = was.keys()[i]; const Json& v = was.items()[i]; if ((own.has(k) && own[k].dump() == v.dump()) || (k == "rays" && !j.has("format") && v.isString() && v.str() == "Half")) continue; kept.set(k, v); } j.set("render", std::move(kept));
    }
    for (size_t i = 0; i < j.size(); i++) { s_options.set(j.keys()[i], j.items()[i]); game::applyOption(j.keys()[i], j.items()[i]); }
}
void App::applyVolumes() { if (s_options.has("volume")) game::applyOption("volume", s_options["volume"]); }
void App::updateServices(bool leaving) {
    if (!leaving) tune(*this);
    if (window && !desc.editor && s_persist && !leaving) { /* F11 and Alt+Enter change the window by themselves */ static bool was = window->fullscreen(); if (input::pressed(Key::F11) && input::binding("fullscreen").empty()) window->setFullscreen(!window->fullscreen()); if (window->fullscreen() != was) { was = window->fullscreen(); if (s_options["fullscreen"].b() != was) { s_options.set("fullscreen", was); s_optionsChanged = timeSeconds(); } } }
    if (s_optionsChanged > 0 && (leaving || timeSeconds() - s_optionsChanged > .5)) { s_optionsChanged = 0; if (s_persist) { fs::createDirectories(dir()); s_options.set("format", 2); s_options.save(dir() + "/options.json"); } } if (leaving) { while (s_writing > 0 || (s_loading && !s_loading->done)) std::this_thread::sleep_for(std::chrono::milliseconds(1)); s_loading = nullptr; return; }
    if (!s_loading || !s_loading->done) return; auto l = std::exchange(s_loading, nullptr); if (!l->error.empty()) { CORE_ERROR("saved game '%s': %s", l->name.c_str(), l->error.c_str()); return; } if (!simulating()) return;
    const Json& f = l->file; Json s = Json::object(); s.set("settings", world.settings).set("next", f["next"]).set("entities", std::move(l->entities)); s_data = f["data"]; streaming->restore(f["parts"]); swapWorld(s, f["scene"].str(), f["time"].f(), [&] { terrain::applyChanges(f["terrain"]); }, [&] { for (auto& b : f["moving"].items()) if (Entity e = world.byStableId(b[0].u())) { physics->setVelocity(e, b[1].f3()); physics->setAngularVelocity(e, b[2].f3()); } }, true); CORE_INFO("loaded the saved game '%s'", l->name.c_str());
}

namespace ui {
static string s_waiting; // the action that waits for its new key
bool settingsMenu(float2 p, float2 z) {
    using namespace game; App& a = *app(); auto& s = a.renderer->settings; static i32 page = 0; const f32 gap = 8; if (s_waiting.empty() && tabs(p, {z.x + 8, 56}, page, {tr("Graphics"), tr("Sound"), tr("Controls")})) {} f32 y = p.y + 76; const float2 size{z.x, 52}; auto row = [&] { const float2 q{p.x, y}; y += size.y + gap; return q; }; auto render = [](const char* k, i32 v) { setOption("render", Json::object().set(k, v)); };
    auto pick = [&](const char* label, i32 now, const vector<std::pair<const char*, i32>>& all) { vector<string> names; i32 v = 0; for (i32 i = 0; i < i32(all.size()); i++) { names.push_back(tr(all[i].first)); if (all[i].second == now) v = i; } return choice(tr(label), row(), size, v, names) ? all[v].second : -1; }; i32 v;
    if (page == 0) {
        const auto before = render; auto render = [&](const char* k, i32 v) { before(k, v); setOption("tuned", true); };
        const bool rays = rhi::caps().raytracing; if (rays) if ((v = pick("Lighting", s.lighting, {{"Ray tracing", 0}, {"Fast, without rays", 1}})) >= 0) render("lighting", v); const bool fast = s.lighting == 1 || !rays;
        if (fast) { if ((v = pick("Shadows", s.shadowQuality, {{"Low", 0}, {"Medium", 1}, {"High", 2}})) >= 0) render("shadowQuality", v); } else { vector<std::pair<const char*, i32>> d{{"Automatic", 0}, {"Built-in", 2}}; if (dlss::rrAvailable()) d.insert(d.begin() + 1, {"DLSS Ray Reconstruction", 1}); if ((v = pick("Noise filter", s.denoiser, d)) >= 0) render("denoiser", v); if ((v = pick("Rays", s.rays, {{"Adaptive", 2}, {"Half", 1}, {"Full", 0}})) >= 0) render("rays", v); }
        vector<std::pair<const char*, i32>> up; if (dlss::available()) up.push_back({"DLSS", 0}); if (fsr::available()) up.push_back({"FSR", 3}); up.push_back({"TAA", 1}); if ((v = pick("Upscaling", !dlss::available() && s.upscaler == 0 ? 1 : s.upscaler, up)) >= 0) render("upscaler", v); if ((v = pick("Resolution", s.quality, {{"Native", 0}, {"Quality", 1}, {"Balanced", 2}, {"Performance", 3}, {"Ultra performance", 4}})) >= 0) render("quality", v);
        const u32 now = option("textures").u(); if ((v = pick("Textures", i32(now), {{"Low", 512}, {"Medium", 1024}, {"High", 2048}, {"Full", 0}})) >= 0) setOption("textures", u32(v)); if (a.window) { bool f = a.window->fullscreen(); if (toggle(tr("Full screen"), row(), size, f)) setOption("fullscreen", f); } bool sync = option("vsync").b(a.project.vsync); if (toggle(tr("Vertical sync"), row(), size, sync)) setOption("vsync", sync); bool f = option("showFps").b(); if (toggle(tr("Show frame rate"), row(), size, f)) setOption("showFps", f); if (a.desc.packaged && button(option("tuned").b() ? tr("Choose automatically") : tr("Choosing, go on playing ..."), row(), size, option("tuned").b())) { setOption("render", componentToJson(renderSettingsType(), &a.project.render, false, false)); s_options.set("render", Json::object()); setOption("tuned", false); }
    } else if (page == 1) {
        static const std::pair<const char*, const char*> buses[] = {{"master", "Volume"}, {"music", "Music"}, {"sfx", "Effects"}, {"ambience", "Surroundings"}, {"voice", "Voices"}}; for (auto& [bus, label] : buses) { f32 x = option("volume")[bus].f(1); if (slider(tr(label), row(), size, x, 0, 1)) setOption("volume", Json::object().set(bus, x)); } bool t = option("tracedSound").b(true); if (toggle(tr("Ray traced sound"), row(), size, t)) setOption("tracedSound", t);
    } else {
        f32 m = option("mouse").f(1); if (slider(tr("Mouse speed"), row(), size, m, .2f, 3, .05f)) setOption("mouse", m); bool inv = option("invertY").b(); if (toggle(tr("Mouse up and down reversed"), row(), size, inv)) setOption("invertY", inv); const Json& all = a.project.input; const f32 top = y, w = (z.x - gap) * .5f, h = 46; i32 n = 0;
        for (auto& name : all.keys()) { const float2 q{p.x + (n % 2) * (w + gap), top + (n / 2) * (h + gap)}; n++; const bool me = s_waiting == name; string keys = input::binding(name); if (button("", q, {w, h}, s_waiting.empty() || me) && s_waiting.empty()) { s_waiting = name; continue; } text(q + float2(18, 9), tr(name), {{1, 1, 1, 1}, 22, Align::Left, true, false}); text(q + float2(w - 18, 10), me ? tr("press a key ...") : keys, {me ? float4(1, .8f, .3f, 1) : float4(1, 1, 1, .8f), 20, Align::Right, false, false});
            if (me) { if (input::pressed(Key::Escape)) { s_waiting.clear(); y = top + ((i32(all.size()) + 1) / 2) * (h + gap) + gap; button(tr("Back"), {p.x, p.y + z.y - 58}, {z.x, 58}, false); return true; } if (const string k = input::listen(); !k.empty()) { string rest; const bool pad = k.rfind("Pad", 0) == 0; size_t i = 0; while (i < keys.size()) { size_t e = keys.find(' ', i); if (e == string::npos) e = keys.size(); const string one = keys.substr(i, e - i); i = e + 1; if (!one.empty() && (one.rfind("Pad", 0) == 0) != pad) rest += " " + one; } setOption("input", Json::object().set(name, k + rest)); s_waiting.clear(); } } }
        y = top + ((n + 1) / 2) * (h + gap); if (n && button(tr("Reset keys"), {p.x, y}, {w, h}, s_waiting.empty())) for (size_t i = 0; i < all.size(); i++) setOption("input", Json::object().set(all.keys()[i], all.items()[i].str()));
    }
    return !(button(tr("Back"), {p.x, p.y + z.y - 58}, {z.x, 58}, s_waiting.empty()) || (s_waiting.empty() && (input::pressed(PadButton::B) || input::pressed(Key::Escape))));
}
} // namespace ui
} // namespace core
