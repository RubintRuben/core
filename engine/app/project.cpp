#include "app/project.h"
#include "base/file.h"
#include <windows.h>

namespace core {
string engineDir() { static string d = fs::parent(fs::executableDir()); return d; }
string projectsDir() { static string d = fs::homeDir() + "/CoreProjects"; return d; }
string projectPath(string_view p, bool create) {
    string here = fs::absolute(p); if (p.empty() || p[0] == '.' || p.find_first_of("/\\:") != string_view::npos) return here; if (!create && fs::exists(here + "/project.json")) return here;
    string there = projectsDir() + "/" + string(p); return create || fs::exists(there + "/project.json") ? there : here;
}
bool loadProject(string_view dir, Project& p, string& error) {
    Project n; n.dir = fs::absolute(dir); Json j = Json::load(n.file(), &error); if (!j.isObject()) { error = "no valid project.json in " + n.dir + (error.empty() ? "" : ": " + error); return false; }
    n.name = j["name"].str("Game"); n.startScene = j["startScene"].str(n.startScene); n.width = j["window"]["width"].u(1600); n.height = j["window"]["height"].u(900); n.fullscreen = j["window"]["fullscreen"].b(); n.vsync = j["window"]["vsync"].b(true); componentFromJson(renderSettingsType(), &n.render, j["render"]); if (j["input"].isObject()) n.input = j["input"]; for (auto& i : j["include"].items()) n.include.push_back(i.str()); p = std::move(n); return true;
}
bool saveProject(const Project& p) {
    Json w = Json::object(); w.set("width", p.width).set("height", p.height).set("fullscreen", p.fullscreen).set("vsync", p.vsync); Json inc = Json::array(); for (auto& i : p.include) inc.push(i);
    Json j = Json::object(); j.set("name", p.name).set("engine", kEngineVersionString).set("startScene", p.startScene).set("window", w).set("render", componentToJson(renderSettingsType(), &p.render)).set("include", inc); if (p.input.size()) j.set("input", p.input); return j.save(p.file());
}
static const char* kScene = R"({
  "core": 1,
  "settings": {},
  "entities": [
    {"id": 1, "name": "Environment", "components": {"Environment": {"sunAzimuth": 35, "sunElevation": 42}, "PostProcess": {}}},
    {"id": 2, "name": "Camera", "position": [0, 1.7, 6], "rotation": [-6, 0, 0], "components": {"Camera": {"fov": 60}}},
    {"id": 3, "name": "Ground", "scale": [60, 1, 60], "components": {"MeshRenderer": {"model": "core:plane", "materials": ["assets/materials/ground.mat"]}, "Collider": {"shape": "Box", "size": [1, 0.1, 1], "center": [0, -0.05, 0]}}},
    {"id": 4, "name": "Cube", "position": [0, 0.5, 0], "rotation": [0, 30, 0], "components": {"MeshRenderer": {"model": "core:cube", "materials": ["assets/materials/orange.mat"]}, "RigidBody": {}, "Spinner": {"speed": 40}}},
    {"id": 5, "name": "Sphere", "position": [1.6, 0.5, 0.4], "components": {"MeshRenderer": {"model": "core:sphere", "materials": ["assets/materials/metal.mat"]}, "RigidBody": {}}}
  ]
}
)";
static const char* kGame = R"(// Game code. Every .cpp file in src/ is compiled into Game.dll; the editor rebuilds and reloads it when a file changes.
#include "core.h"
using namespace core;

// A component: plain fields (shown in the inspector, saved in scenes) plus optional start / update / fixedUpdate / onCollision / stop.
struct Spinner {
    float speed = 45; // degrees per second
    void update(World& w, Entity e, float dt) {
        Transform t = w.local(e);
        t.rotation = axisAngle({0, 1, 0}, radians(speed) * dt) * t.rotation;
        w.setLocal(e, t);
    }
};
CORE_COMPONENT(Spinner, CORE_FIELD(speed, Range{-720, 720}, Tip{"degrees per second"}))
)";
bool createProject(string_view d, string_view name, string& error) {
    string dir = fs::absolute(d); if (fs::exists(dir + "/project.json")) { error = "a project already exists in " + dir; return false; } if (!fs::list(dir).empty()) { error = dir + " is not empty"; return false; }
    if (!fs::createDirectories(dir + "/assets/materials") || !fs::createDirectories(dir + "/scenes") || !fs::createDirectories(dir + "/src")) { error = "cannot create " + dir; return false; } Project p; p.dir = dir; p.name = name.empty() ? fs::fileName(dir) : string(name); bool ok = saveProject(p);
    ok &= fs::writeText(dir + "/scenes/main.scene", kScene) && fs::writeText(dir + "/src/game.cpp", kGame) && fs::writeText(dir + "/.gitignore", ".core/\nbuild/\nshots/\n"); ok &= fs::writeText(dir + "/assets/materials/ground.mat", "{\n  \"baseColor\": [0.32, 0.32, 0.33, 1],\n  \"roughness\": 0.65\n}\n") && fs::writeText(dir + "/assets/materials/orange.mat", "{\n  \"baseColor\": [0.9, 0.25, 0.05, 1],\n  \"roughness\": 0.35\n}\n") && fs::writeText(dir + "/assets/materials/metal.mat", "{\n  \"baseColor\": [0.95, 0.93, 0.88, 1],\n  \"metallic\": 1,\n  \"roughness\": 0.08\n}\n");
    string guide = "# " + p.name + "\n\nA game made with Core Engine. Read `" + engineDir() + "/CLAUDE.md` first: scene format, components, C++ API and the command line are described there.\n\n- Run: `" + engineDir() + "/core.cmd run .`\n- Edit: `" + engineDir() + "/core.cmd edit .`\n- Look at it without a window: `" + engineDir() + "/core.cmd shot . --out shot.png`\n"; ok &= fs::writeText(dir + "/CLAUDE.md", guide); if (!ok) error = "cannot write to " + dir; return ok;
}

// ---- game module --------------------------------------------------------------------------------------------------------
static vector<string> sources(const string& dir) { vector<string> r; for (auto& e : fs::list(dir + "/src", true)) if (!e.directory && (fs::extension(e.name) == ".cpp")) r.push_back(e.path); std::sort(r.begin(), r.end()); return r; }
bool GameModule::hasSource(const string& dir) const { return !sources(dir).empty(); }
u64 GameModule::newestSource(const string& dir) const { u64 t = 0; for (auto& e : fs::list(dir + "/src", true)) if (!e.directory) { string x = fs::extension(e.name); if (x == ".cpp" || x == ".h" || x == ".hpp") t = max(t, e.mtime); } return t; }
static bool environment(string& log) { // MSVC variables, cached by core.cmd
    static bool done = false; if (done) return true; string file = engineDir() + "/build/vcenv.txt", t; if (!fs::exists(file)) fs::runProcess("cmd /c \"\"" + engineDir() + "/core.cmd\" vcenv\"", &log); if (!fs::readText(file, t)) { log += "the C++ build tools were not found (build/vcenv.txt)"; return false; }
    if (t.size() > 3 && u8(t[0]) == 0xEF) t = t.substr(3); for (size_t a = 0; a < t.size();) { size_t e = t.find('\n', a); if (e == string::npos) e = t.size(); string l = t.substr(a, e - a); while (!l.empty() && (l.back() == '\r')) l.pop_back(); size_t q = l.find('='); if (q != string::npos) SetEnvironmentVariableW(widen(l.substr(0, q)).c_str(), widen(l.substr(q + 1)).c_str()); a = e + 1; } done = true; return true;
}
// Only the lines that matter: errors, warnings and their notes, with paths relative to the project
static string diagnostics(const string& log, const string& dir) {
    string out; int n = 0; bool keep = false; for (size_t i = 0; i < log.size() && n < 40;) { size_t e = min(log.find('\n', i), log.size()); string l = log.substr(i, e - i); i = e + 1; while (!l.empty() && l.back() == '\r') l.pop_back();
        bool d = l.find("error C") != string::npos || l.find("error LNK") != string::npos || l.find("warning C") != string::npos || l.find("fatal error") != string::npos; if (l.find(": note:") != string::npos) d = keep; keep = d; if (!d) continue;
        for (char& c : l) if (c == '\\') c = '/'; for (size_t p; (p = l.find(dir + "/")) != string::npos;) l.erase(p, dir.size() + 1); out += (out.empty() ? "" : "\n") + l; n++; } return out.empty() ? log : out;
}
bool GameModule::build(const string& dir) {
    log.clear(); auto src = sources(dir); if (src.empty()) return true; if (!environment(log)) return false; string eng = engineDir(), out = dir + "/.core/build"; fs::createDirectories(out); auto q = [](string s) { string r; for (char c : s) { if (c == ' ' || c == ':' || c == '$') r += '$'; r += c; } return r; };
    string flags = "/nologo /std:c++20 /O2 /Ob3 /arch:AVX2 /fp:fast /MD /EHsc /utf-8 /W3 /wd4251 /wd4275 /wd4244 /wd4267 /wd4305 /Zc:preprocessor /Z7 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /DCORE_GAME_BUILD \"/I" + eng + "/engine\" \"/I" + dir + "/src\"";
    string n = "ninja_required_version = 1.5\nmsvc_deps_prefix = Note: including file:\nflags = " + flags + "\nrule pch\n  command = cl $flags /c /Yccore.h /Fpcore.pch /Fo$out $in /showIncludes\n  deps = msvc\nrule cc\n  command = cl $flags /c /Yucore.h /Fpcore.pch /FIcore.h /Fo$out $in /showIncludes\n  deps = msvc\nrule link\n  command = link /nologo /DLL /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /PDB:Game_$$.pdb /OUT:$out $in \"" + eng + "/bin/lib/CoreEngine.lib\"\n";
    size_t bad = n.find("/PDB:Game_$$.pdb "); n.erase(bad, 17); n += "build core.obj | core.pch: pch " + q(eng + "/tools/game_module.cpp") + "\n"; string objs = "core.obj"; hash_map<string, int> used; for (auto& s : src) { string o = fs::stem(s); if (int k = used[o]++) o += format("_%d", k); o += ".obj"; if (o == "core.obj") o = "core_.obj"; n += "build " + q(o) + ": cc " + q(s) + " | core.pch\n"; objs += " " + q(o); } n += "build Game.dll: link " + objs + " | " + q(eng + "/bin/lib/CoreEngine.lib") + "\ndefault Game.dll\n";
    string old; fs::readText(out + "/build.ninja", old); if (old != n) fs::writeText(out + "/build.ninja", n); SetEnvironmentVariableW(L"VSLANG", L"1033"); f64 t = timeSeconds(); i32 rc = fs::runProcess("\"" + eng + "/third_party/ninja/ninja.exe\"", &log, out, 300000); if (rc) { log = diagnostics(log, dir); CORE_ERROR("game code does not compile:\n%s", log.c_str()); return false; } if (log.find("no work to do") == string::npos) CORE_INFO("game code compiled in %.1f s", timeSeconds() - t); return true;
}
bool GameModule::load(const string& dir, bool packaged) {
    string path = packaged ? fs::executableDir() + "/Game.dll" : dir + "/.core/build/Game.dll"; if (!fs::exists(path)) return packaged; string use = path;
    if (!packaged) { for (auto& e : fs::list(dir + "/.core/build")) if (e.name.rfind("live_", 0) == 0) DeleteFileW(widen(e.path).c_str()); /* our own copies; the ones still in use stay */ use = dir + format("/.core/build/live_%u_%u.dll", unsigned(GetCurrentProcessId()), counter++); if (!fs::copyFile(path, use)) { CORE_ERROR("cannot copy %s", path.c_str()); return false; } }
    runStaticRegistrations(); setRegisteringGame(true); dll = LoadLibraryW(widen(use).c_str()); if (!dll) { setRegisteringGame(false); CORE_ERROR("cannot load %s (error %lu)", use.c_str(), GetLastError()); return false; } runStaticRegistrations(); setRegisteringGame(false); return true;
}
void GameModule::unload() { if (!dll) return; unregisterGameComponents(); FreeLibrary(HMODULE(dll)); dll = nullptr; }
} // namespace core
