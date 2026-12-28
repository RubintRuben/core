#include "app/project.h"
#include "base/file.h"
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <functional>

namespace core {
string engineDir() { static string d = fs::parent(fs::executableDir()); return d; }
string projectsDir() { static string d = [] { wchar_t b[1024]; const DWORD n = GetEnvironmentVariableW(L"CORE_PROJECTS", b, 1024); return n && n < 1024 ? fs::normalize(narrow(b)) : fs::homeDir() + "/CoreProjects"; }(); return d; }
string projectPath(string_view p, bool create) {
    string here = fs::absolute(p); if (p.empty() || p[0] == '.' || p.find_first_of("/\\:") != string_view::npos) return here; if (!create && fs::exists(here + "/project.json")) return here;
    string there = projectsDir() + "/" + string(p); return create || fs::exists(there + "/project.json") ? there : here;
}
bool loadProject(string_view dir, Project& p, string& error) {
    Project n; n.dir = fs::absolute(dir); Json j = Json::load(n.file(), &error); if (!j.isObject()) { error = "no valid project.json in " + n.dir + (error.empty() ? "" : ": " + error); return false; }
    n.name = j["name"].str("Game"); n.startScene = j["startScene"].str(n.startScene); n.width = j["window"]["width"].u(1600); n.height = j["window"]["height"].u(900); n.fullscreen = j["window"]["fullscreen"].b(); n.vsync = j["window"]["vsync"].b(true); componentFromJson(renderSettingsType(), &n.render, j["render"]); if (j["input"].isObject()) n.input = j["input"]; n.icon = j["icon"].str(); if (j["package"].isObject()) n.package = j["package"]; for (auto& i : j["include"].items()) n.include.push_back(i.str()); p = std::move(n); return true;
}
bool saveProject(const Project& p) {
    Json w = Json::object(); w.set("width", p.width).set("height", p.height).set("fullscreen", p.fullscreen).set("vsync", p.vsync); Json inc = Json::array(); for (auto& i : p.include) inc.push(i);
    Json j = Json::object(); j.set("name", p.name).set("engine", kEngineVersionString).set("startScene", p.startScene).set("window", w).set("render", componentToJson(renderSettingsType(), &p.render)).set("include", inc); if (!p.icon.empty()) j.set("icon", p.icon); if (p.package.size()) j.set("package", p.package); if (p.input.size()) j.set("input", p.input); return j.save(p.file());
}
// ---- the folder with the projects ---------------------------------------------------------------------------------------
string fileNameFor(string_view name) { string r; for (char c : name) r += u8(c) < 32 || strchr("<>:\"/\\|?*", c) ? '_' : c; while (!r.empty() && (r.back() == ' ' || r.back() == '.')) r.pop_back(); return r; }
vector<Template> projectTemplates() { vector<Template> v; for (auto& e : fs::list(engineDir() + "/templates")) if (Json j = e.directory ? Json::load(e.path + "/template.json") : Json(); j.isObject()) v.push_back({e.name, j["title"].str(e.name), j["about"].str(), e.path, j["order"].i(99)}); std::stable_sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.order < y.order; }); return v; }
static bool copyTree(const string& from, const string& to, const std::function<bool(const string&)>& skip, const std::function<bool(const string&, f32)>& show, string& error) {
    vector<fs::Entry> v; std::function<void(const string&)> walk = [&](const string& d) { for (auto& e : fs::list(d)) { if (skip(fs::relative(e.path, from))) continue; if (e.directory) { fs::createDirectories(to + "/" + fs::relative(e.path, from)); walk(e.path); } else v.push_back(e); } }; walk(from); u64 all = 1, done = 0; for (auto& e : v) all += e.size;
    for (auto& e : v) { const string p = fs::relative(e.path, from); if (show && !show(p, f32(f64(done) / f64(all)))) { error = "cancelled"; return false; } if (!fs::copyFile(e.path, to + "/" + p)) { error = "cannot copy " + p; return false; } done += e.size; } return true;
}
bool createProject(string_view d, string_view name, string& error, string_view style) {
    string dir = fs::absolute(d); if (fs::exists(dir + "/project.json")) { error = "a project already exists in " + dir; return false; } if (!fs::list(dir).empty()) { error = dir + " is not empty"; return false; } const string from = engineDir() + "/templates/" + string(style.empty() ? "starter" : style); if (!fs::exists(from + "/project.json")) { error = "there is no template " + from; return false; }
    if (!fs::createDirectories(dir + "/assets") || !fs::createDirectories(dir + "/scenes") || !fs::createDirectories(dir + "/src")) { error = "cannot create " + dir; return false; } if (!copyTree(from, dir, [](const string& p) { return p == "template.json" || p == "preview.png"; }, nullptr, error)) return false; if (fs::exists(from + "/preview.png")) fs::copyFile(from + "/preview.png", dir + "/.core/preview.png");
    Project p; if (!loadProject(dir, p, error)) return false; p.name = name.empty() ? fs::fileName(dir) : string(name); bool ok = saveProject(p) && fs::writeText(dir + "/.gitignore", ".core/\nbuild/\nshots/\n");
    string guide = "# " + p.name + "\n\nA game made with Core Engine. Read `" + engineDir() + "/CLAUDE.md` first: scene format, components, C++ API and the command line are described there.\n\n- Run: `" + engineDir() + "/core.cmd run .`\n- Edit: `" + engineDir() + "/core.cmd edit .`\n- Look at it without a window: `" + engineDir() + "/core.cmd shot . --out shot.png`\n"; ok &= fs::writeText(dir + "/CLAUDE.md", guide); if (!ok) error = "cannot write to " + dir; return ok;
}
bool renameProject(const string& dir, string_view name, string& newDir, string& error) { // the name of the game and its folder
    const string safe = fileNameFor(name); if (safe.empty()) { error = "this is not a name"; return false; } Project p; if (!loadProject(dir, p, error)) return false; newDir = fs::join(fs::parent(dir), safe);
    if (newDir != dir) { if (toLower(newDir) != toLower(dir) && fs::exists(newDir)) { error = newDir + " already exists"; return false; } if (!fs::moveFile(dir, newDir)) { error = "the folder cannot be renamed. Is a file of it open in another program?"; return false; } }
    p.dir = newDir; p.name = string(name); if (saveProject(p)) return true; error = "cannot write " + p.file(); return false;
}
bool copyProject(const string& dir, string_view name, string& newDir, string& error, const std::function<bool(const string&, f32)>& show) { // without what can be made again
    const string safe = fileNameFor(name); if (safe.empty()) { error = "this is not a name"; return false; } newDir = fs::join(fs::parent(dir), safe); if (fs::exists(newDir)) { error = newDir + " already exists"; return false; } if (!fs::createDirectories(newDir)) { error = "cannot create " + newDir; return false; }
    if (!copyTree(dir, newDir, [](const string& p) { return p == ".core" || p == "build" || p == "shots"; }, show, error)) { std::error_code e; std::filesystem::remove_all(widen(newDir), e); /* our own half copy */ return false; } if (fs::exists(dir + "/.core/preview.png")) fs::copyFile(dir + "/.core/preview.png", newDir + "/.core/preview.png"); Project p; if (!loadProject(newDir, p, error)) return false; p.name = string(name); if (saveProject(p)) return true; error = "cannot write " + p.file(); return false;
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
