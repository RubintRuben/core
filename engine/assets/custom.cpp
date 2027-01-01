#include "assets/custom.h"
#include "assets/assets.h"
#include "base/file.h"
#include "base/jobs.h"
#include <algorithm>

namespace core::custom {
static struct { vector<std::unique_ptr<Shader>> list; string dir; f64 added = -9; bool packaged = false, dirty = false; } s;
static const char* kTypes[] = {"float", "float2", "float3", "float4", "color", "int", "texture", "normalmap", "datamap"}; static const u32 kSize[] = {1, 2, 3, 4, 3, 1, 1, 1, 1};
const vector<std::unique_ptr<Shader>>& all() { return s.list; }
const Shader* byId(u32 id) { for (auto& h : s.list) if (h->id == id) return h.get(); return nullptr; }
static Json numbers(const string& t) { Json j = Json::parse("[" + t + "]"); return j.size() == 1 ? j[0] : j; }
static bool numeric(const string& t) { return !t.empty() && t.find_first_not_of("0123456789+-.eE,") == string::npos; }
// //! type name [default] [lo..hi] [tip]
static void parse(Shader& h) {
    h.params.clear(); h.about.clear(); h.error.clear(); h.surface = h.alpha = h.vertex = h.shared = false; string t; if (!fs::readText(h.file, t)) { h.error = "file not found: " + h.path; return; } h.time = fs::modifiedTime(h.file); u32 at = 0; bool head = true;
    for (size_t i = 0; i < t.size();) {
        size_t e = min(t.find('\n', i), t.size()); string l = t.substr(i, e - i); i = e + 1; while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back(); size_t b = l.find_first_not_of(" \t"); if (b == string::npos) continue; l = l.substr(b);
        auto has = [&](const char* n) { size_t p = l.find(n); return p != string::npos && l.find("//") > p; }; h.surface |= has("void surface("); h.alpha |= has("float alpha("); h.vertex |= has("void vertex(");
        if (l.rfind("//!", 0) != 0) { if (head && l.rfind("//", 0) == 0) h.about += (h.about.empty() ? "" : " ") + l.substr(min(l.find_first_not_of("/ "), l.size())); else if (l.rfind("//", 0) != 0) head = false; continue; }
        vector<string> w; for (size_t a = 3; a < l.size();) { a = l.find_first_not_of(" \t=", a); if (a == string::npos) break; size_t z = min(l.find_first_of(" \t", a), l.size()); w.push_back(l.substr(a, z - a)); a = z; } if (w.size() == 1 && w[0] == "shared") { h.shared = true; continue; } if (w.size() < 2) { h.error = "a parameter needs a type and a name: " + l; return; }
        Param p; int type = -1; for (int k = 0; k < 9; k++) if (w[0] == kTypes[k]) type = k; if (type < 0) { h.error = "unknown parameter type " + w[0]; return; } p.type = Type(type); p.name = w[1]; p.offset = at; at += kSize[type]; if (at > 32) { h.error = "more than 32 numbers of parameters"; return; }
        size_t k = 2; const bool tex = p.type >= Type::Texture; if (k < w.size() && w[k].find("..") == string::npos && (tex ? w[k].find('.') != string::npos : numeric(w[k]))) { p.def = tex ? Json(w[k]) : numbers(w[k]); k++; } else p.def = tex ? Json("") : Json(0);
        if (k < w.size()) if (size_t d = w[k].find(".."); d != string::npos && numeric(w[k].substr(0, d))) { p.lo = f32(atof(w[k].c_str())); p.hi = f32(atof(w[k].c_str() + d + 2)); k++; } for (; k < w.size(); k++) p.tip += (p.tip.empty() ? "" : " ") + w[k]; h.params.push_back(std::move(p));
    }
    if (!h.surface && !h.alpha && !h.vertex) h.error = "defines none of: void surface(, float alpha(, void vertex(";
}
static string body(const Shader& h) { // the parameters and the file itself, in a namespace of its own
    string o = format("namespace cs%u {\nstruct Params { ", h.id); auto type = [](Type t) { return t == Type::Color ? "float3" : t >= Type::Texture ? "uint" : kTypes[int(t)]; }; for (auto& p : h.params) o += string(type(p.type)) + " " + p.name + "; "; if (h.params.empty()) o += "uint none; "; o += "};\nParams load(uint m) { Params p = (Params)0; if (g_frame.materialParams == NO_INDEX) return p; StructuredBuffer<ParamBlock> b = ResourceDescriptorHeap[g_frame.materialParams]; ";
    for (auto& p : h.params) { const u32 n = kSize[int(p.type)]; string v; for (u32 i = 0; i < n; i++) v += format("%sb[m].v[%u]", i ? ", " : "", p.offset + i); o += "p." + p.name + " = " + (p.type >= Type::Texture ? v : p.type == Type::Int ? "asint(" + v + ")" : n == 1 ? "asfloat(" + v + ")" : format("asfloat(uint%u(", n) + v + "))") + "; "; }
    return o + "return p; }\n#include \"" + h.file + "\"\n}\n";
}
static string dispatch(const vector<const Shader*>& v) {
    string a, b, c; for (auto* h : v) { if (h->surface) a += format(" case %u: cs%u::surface(s, cs%u::load(i.material), i); break;", h->id, h->id, h->id); if (h->alpha) b += format(" case %u: return cs%u::alpha(a, cs%u::load(i.material), i);", h->id, h->id, h->id); if (h->vertex) c += format(" case %u: cs%u::vertex(v, cs%u::load(material)); break;", h->id, h->id, h->id); }
    return "void customSurface(uint id, inout Surface s, SurfaceInput i) { switch (id) {" + a + " default: break; } }\nfloat customAlpha(uint id, float a, SurfaceInput i) { switch (id) {" + b + " default: return a; } }\nvoid customVertex(uint id, inout Vertex v, uint material) { switch (id) {" + c + " default: break; } }\n";
}
static void check(Shader& h) { // on its own first, so that a mistake never reaches the shaders of the engine
    if (!h.error.empty()) return; string f = s.dir + format("/check_%u.hlsl", h.id); fs::writeText(f, "#define CORE_CUSTOM_CHECK\n#include \"include/material.hlsl\"\n" + body(h) + dispatch({&h}) + "struct Push { uint o, i; }; ConstantBuffer<Push> g : register(b0);\n[numthreads(1, 1, 1)] void main() { RWByteAddressBuffer o = ResourceDescriptorHeap[g.o]; Surface s = o.Load<Surface>(0); SurfaceInput i = o.Load<SurfaceInput>(1024); Vertex v = o.Load<Vertex>(2048); customSurface(g.i, s, i); customVertex(g.i, v, g.i); o.Store<Surface>(0, s); o.Store<Vertex>(2048, v); o.Store(4096, customAlpha(g.i, 1, i)); }\n");
    string e; if (rhi::checkShader(f, "main", e)) return; string out; int n = 0; for (size_t i = 0; i < e.size() && n < 12;) { size_t z = min(e.find('\n', i), e.size()); string l = e.substr(i, z - i); i = z + 1; if (l.find("error:") == string::npos) continue; if (size_t p = l.find(h.file); p != string::npos) l = h.path + l.substr(p + h.file.size()); out += (out.empty() ? "" : "\n") + l; n++; } h.error = out.empty() ? e : out;
}
static string fileOf(string_view path) { return fs::absolute(path.rfind("core:", 0) == 0 ? rhi::shaderDir() + "/materials/" + string(path.substr(5)) + ".hlsl" : assets::sourcePath(path)); }
Shader* get(string_view path) {
    for (auto& h : s.list) if (h->path == path) return h.get(); auto h = std::make_unique<Shader>(); h->path = path; h->id = u32(s.list.size()) + 1; h->file = fileOf(path);
    if (s.packaged) h->error = "not part of this build: " + h->path; else { parse(*h); check(*h); } if (!h->error.empty()) CORE_ERROR("shader %s: %s", h->path.c_str(), h->error.c_str()); s.dirty = true; s.added = timeSeconds(); s.list.push_back(std::move(h)); return s.list.back().get();
}
static Json param(const Param& p) { Json j = Json::object(); j.set("name", p.name).set("type", kTypes[int(p.type)]).set("default", p.def); if (p.lo > -1e29f) j.set("min", p.lo).set("max", p.hi); if (!p.tip.empty()) j.set("tip", p.tip); return j; }
Json describe(const Shader& h) { Json a = Json::array(); for (auto& p : h.params) a.push(param(p)); Json j = Json::object(); j.set("name", h.path).set("about", h.about).set("surface", h.surface).set("alpha", h.alpha).set("vertex", h.vertex); if (!h.error.empty()) j.set("error", h.error); return j.set("params", a); }
u32 pending() { return (s.dirty && !s.packaged ? 1 : 0) + rhi::shadersCompiling(); }
bool update(bool look, bool loading) {
    if (s.packaged) return false; bool changed = false; if (look) for (auto& h : s.list) if (u64 t = fs::modifiedTime(h->file); t && t != h->time) { parse(*h); check(*h); if (h->error.empty()) CORE_INFO("shader %s changed", h->path.c_str()); else CORE_ERROR("shader %s: %s", h->path.c_str(), h->error.c_str()); h->time = t; s.dirty = changed = true; }
    if (!s.dirty || rhi::shadersCompiling() || (loading && timeSeconds() - s.added < 1.5)) return changed; /* a scene that loads brings its shaders one after the other: build them together */ s.dirty = false; vector<const Shader*> good; string o; for (auto& h : s.list) if (h->error.empty()) { good.push_back(h.get()); o += body(*h); }
    string f = s.dir + "/custom.hlsl", old, text = format("#define CORE_CUSTOM %zu\n", good.size()) + o + dispatch(good); if (!fs::readText(f, old) || old != text) fs::writeText(f, text); { string names; for (auto* h : good) names += h->path + "\n"; const string l = s.dir + "/list.txt"; if (!fs::readText(l, old) || old != names) fs::writeText(l, names); } rhi::setProjectShaders(good.empty() ? "" : f); rhi::reloadChangedShaders(); return changed;
}
void init(const string& dir, const Json* pack) {
    s = {}; rhi::setProjectShaders(""); s.packaged = pack != nullptr; s.dir = dir + "/.core/shaders"; if (!pack) { // The same ones in the same order as last time. Their numbers are part of every shader of the engine: counted in the order in which a scene happens to load them, all of those were compiled again, for half a minute in the middle of a game
        fs::createDirectories(s.dir); string t; vector<string> names; if (fs::readText(s.dir + "/list.txt", t)) for (size_t i = 0; i < t.size();) { const size_t e = min(t.find('\n', i), t.size()); if (e > i) names.push_back(t.substr(i, e - i)); i = e + 1; }
        // And all others that a material of the project asks for, before anything is drawn. Found one scene after the other they came too late: a house in a wood stood there white for half a minute, and the light was learned from that
        vector<string> more; std::function<void(const string&)> look = [&](const string& at) { for (auto& f : fs::list(at)) { if (f.name.empty() || f.name[0] == '.' || (at == dir && f.name == "build")) continue; if (f.directory) { look(f.path); continue; } if (fs::extension(f.name) != ".mat" || !fs::readText(f.path, t)) continue; for (size_t z = t.find(".hlsl\""); z != string::npos; z = t.find(".hlsl\"", z + 1)) if (const size_t a = t.rfind('"', z); a != string::npos) more.push_back(t.substr(a + 1, z + 4 - a)); } }; look(dir); std::sort(more.begin(), more.end());
        for (auto& n : more) if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n); vector<std::unique_ptr<Shader>> found; for (auto& n : names) { auto h = std::make_unique<Shader>(); h->path = n; h->file = fileOf(n); if (fs::exists(h->file)) { h->id = u32(found.size()) + 1; found.push_back(std::move(h)); } }
        jobs::parallelFor(u32(found.size()), 1, [&](u32 i) { parse(*found[i]); check(*found[i]); }); for (auto& h : found) if (h->error.empty()) { h->id = u32(s.list.size()) + 1; s.list.push_back(std::move(h)); s.dirty = true; s.added = timeSeconds(); } return; }
    for (auto& j : pack->items()) { auto h = std::make_unique<Shader>(); h->path = j["path"].str(); h->id = u32(s.list.size()) + 1; h->surface = j["surface"].b(); h->alpha = j["alpha"].b(); h->vertex = j["vertex"].b(); h->shared = j["shared"].b(); h->error = j["error"].str(""); for (auto& q : j["params"].items()) { Param p; p.name = q["name"].str(); p.type = Type(q["type"].i()); p.offset = q["offset"].u(); p.def = q["default"]; h->params.push_back(p); } s.list.push_back(std::move(h)); }
}
void shutdown() { s.list.clear(); s.dirty = false; rhi::setProjectShaders(""); }
Json package() {
    Json a = Json::array(); for (auto& h : s.list) { Json q = Json::array(); for (auto& p : h->params) q.push(Json::object().set("name", p.name).set("type", i32(p.type)).set("offset", p.offset).set("default", p.def)); a.push(Json::object().set("path", h->path).set("surface", h->surface).set("alpha", h->alpha).set("vertex", h->vertex).set("shared", h->shared).set("error", h->error).set("params", q)); } return a;
}
} // namespace core::custom
