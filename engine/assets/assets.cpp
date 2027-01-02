#include "assets/assets.h"
#include "assets/video.h"
#include <shared_mutex>
#include "base/file.h"
#include "assets/custom.h"
#include "base/jobs.h"
#include <mutex>
#include <unordered_set>

namespace core::assets {
GpuTable<gpu::Mesh> g_meshes("mesh table"); GpuTable<gpu::Geometry> g_geometries("geometry table"); GpuTable<gpu::Material> g_materials("material table");
GpuTable<ParamBlock> g_params("material parameters"); u32 g_emissiveVersion = 0, g_materialFlagsVersion = 0, g_materialLook = 0;
namespace {
struct ModelResult { ModelAsset* asset; bool ok; string error; ModelData data; rhi::Buffer buffer; u64 ticket; vector<std::pair<string, u64>> files; };
struct TextureResult { TextureAsset* asset; bool ok; string error; rhi::Texture tex; TextureHeader header; u64 ticket; u32 limit = 0; };
struct Live { u32 w = 0, h = 0, size = 8; vector<u8> px; bool fresh = false; }; // textures that code changes every frame
struct Manager {
    hash_map<TextureAsset*, Live> live; Config cfg; Json manifest; hash_map<string, std::unique_ptr<ModelAsset>> models; hash_map<string, std::unique_ptr<TextureAsset>> textures; hash_map<string, std::unique_ptr<MaterialAsset>> materials; f64 now = 0; std::atomic<u32> textureLimit{0}; bool binding = false; vector<std::unique_ptr<MaterialAsset>> embedded;
    std::mutex mutex; vector<ModelResult> doneModels; vector<TextureResult> doneTextures; std::atomic<u32> inFlight{0}; string importing; f64 importStart = 0; vector<ModelAsset*> changed; std::shared_mutex heavyMutex; std::mutex cookMutex[16]; // small files import side by side, big ones alone so that memory stays bounded
} m;
constexpr u32 kImportVersion = 21, kBuiltinVersion = 8; // the second for core: models

string cookedModelPath(const string& path) {
    if (m.cfg.packaged) { const string& h = m.manifest["models"][path].str(); return h.empty() ? "" : fs::join(m.cfg.cacheDir, h + ".cmodel"); }
    string src = sourcePath(path); u64 h = hashCombine(hashString(toLower(path)), hashCombine(kImportVersion, modelFormat())); if (path.rfind("core:", 0) != 0) { h = hashCombine(h, hashCombine(fs::modifiedTime(src), fs::fileSize(src))); if (u64 t = fs::modifiedTime(src + ".import")) h = hashCombine(h, t); } else h = hashCombine(h, kBuiltinVersion); return fs::join(m.cfg.cacheDir, format("%016llx.cmodel", h));
}
string cookedTexturePath(const string& path, TextureUsage u) {
    if (path[0] == '@') return fs::join(m.cfg.cacheDir, "textures/" + path.substr(1) + ".ctex");
    if (m.cfg.packaged) { const string& h = m.manifest["textures"][format("%s|%d", path.c_str(), int(u))].str(); return h.empty() ? "" : fs::join(m.cfg.cacheDir, "textures/" + h + ".ctex"); }
    string src = sourcePath(path); u64 h = hashCombine(hashCombine(hashString(toLower(path)), kImportVersion * 16 + u64(u)), hashCombine(fs::modifiedTime(src), fs::fileSize(src))); return fs::join(m.cfg.cacheDir, format("textures/%016llx.ctex", h));
}
// Optional settings next to a model, "<file>.import": {"scale": 0.01, "up": "Y" or "Z"}. CAD and scan formats are Z up unless told otherwise.
static void applyImportSettings(const string& src, ImportScene& s) {
    string text, ext = fs::extension(src); Json j; if (fs::readText(src + ".import", text)) { string e; j = Json::parse(text, &e); if (j.isNull()) CORE_WARN("%s.import: %s", src.c_str(), e.c_str()); }
    const bool z = toLower(j["up"].str(ext == ".stl" || ext == ".ply" || ext == ".3mf" || ext == ".off" ? "z" : "y")) == "z"; const f32 k = j["scale"].f(1); if (!z && k == 1) return;
    mat4 fix; if (z) { fix.r[0] = {k, 0, 0, 0}; fix.r[1] = {0, 0, k, 0}; fix.r[2] = {0, -k, 0, 0}; } else { fix.r[0] = {k, 0, 0, 0}; fix.r[1] = {0, k, 0, 0}; fix.r[2] = {0, 0, k, 0}; }
    for (auto& n : s.nodes) if (n.parent < 0) { mat4 w = fix * composeTRS(n.t, n.r, n.s); decomposeTRS(w, n.t, n.r, n.s); } for (auto& p : s.parts) p.transform = fix * p.transform;
}
// Files a model refers to (textures, .bin, .mtl) are listed next to its cooked file, so that a change in any of them imports the model again.
static vector<std::pair<string, u64>> readFileList(const string& cooked) { vector<std::pair<string, u64>> v; string t; if (!fs::readText(cooked + ".files", t)) return v; if (Json j = Json::parse(t); j.isObject()) for (size_t i = 0; i < j.size(); i++) v.push_back({j.keys()[i], strtoull(j.items()[i].str().c_str(), nullptr, 16)}); return v; }
static bool filesUnchanged(const vector<std::pair<string, u64>>& v) { for (auto& [f, t] : v) if (fs::modifiedTime(f) != t) return false; return true; }
// The cache forgets what nobody has needed for a month: models that were changed or deleted, files of older versions
static void used(const string& file) { if (!m.cfg.packaged && fs::age(file) > 1) { fs::touch(file); if (fs::exists(file + ".files")) fs::touch(file + ".files"); } }
static void cleanCache(const string& dir) { u32 n = 0; u64 size = 0; for (auto& e : fs::list(dir, true)) if (!e.directory && e.name.find('.') == 16 && e.name.find_first_not_of("0123456789abcdef") == 16 && fs::age(e.path) > 30 && fs::removeFile(e.path)) n++, size += e.size; if (n) CORE_INFO("cache: %u old files removed, %.0f MB", n, f64(size) / 1048576); }
static bool cookedModelValid(const string& file) { return fs::exists(file) && (m.cfg.packaged || filesUnchanged(readFileList(file))); }
static void note(const string& path) { if (path.rfind("core:", 0) == 0) return; std::lock_guard l(m.mutex); m.importing = path; m.importStart = timeSeconds(); }
bool ensureCookedModel(const string& path, string& file, string& error) {
    file = cookedModelPath(path); if (file.empty()) { error = "not part of this build: " + path; return false; } if (cookedModelValid(file)) { used(file); return true; } if (m.cfg.packaged) { error = "missing " + file; return false; }
    const bool heavy = path.rfind("core:", 0) != 0 && fs::fileSize(sourcePath(path)) > (48ull << 20); std::unique_lock big(m.heavyMutex, std::defer_lock); std::shared_lock small_(m.heavyMutex, std::defer_lock); if (heavy) big.lock(); else small_.lock();
    std::lock_guard l(m.cookMutex[hashString(file) % 16]); if (cookedModelValid(file)) return true; f64 t = timeSeconds(); note(path); ImportScene s; ModelData d;
    if (path.rfind("core:", 0) == 0) { if (!makePrimitive(path.substr(5), s)) { error = "unknown primitive " + path; return false; } }
    else { string src = sourcePath(path); if (!fs::exists(src)) { error = "file not found: " + path; return false; } if (!importScene(src, s, error)) { if (error.empty()) error = "import failed: " + path; return false; } applyImportSettings(src, s); if (fs::extension(src) == ".obj") s.files.push_back(fs::join(fs::parent(src), fs::stem(src) + ".mtl")); for (auto& x : s.textures) if (!x.path.empty()) s.files.push_back(x.path); }
    Json list = Json::object(); for (auto& f : s.files) list.set(f, format("%llx", fs::modifiedTime(f)));
    if (!cookModel(s, fs::parent(sourcePath(path)), m.cfg.cacheDir, d, error)) return false; if (!writeModel(file, d)) { error = "cannot write " + file; return false; } if (!s.files.empty()) list.save(file + ".files");
    if (path.rfind("core:", 0) != 0) CORE_INFO("imported %s: %llu triangles, %zu meshes, %zu materials, %zu clips in %.2f s", path.c_str(), d.triangleCount, d.meshes.size(), d.materials.size(), d.clips.size(), timeSeconds() - t); return true;
}
bool ensureCookedTexture(const string& path, TextureUsage u, string& file, string& error) {
    file = cookedTexturePath(path, u); if (file.empty()) { error = "not part of this build: " + path; return false; } if (fs::exists(file)) { used(file); return true; } if (m.cfg.packaged || path[0] == '@') { error = "missing cooked texture " + path; return false; }
    note(path); Image img; if (!loadImage(sourcePath(path), img, error, true)) return false; vector<u8> b = cookTexture(img, u); if (!fs::writeFile(file, b.data(), b.size())) { error = "cannot write " + file; return false; } return true;
}
bool uploadTexture(span<const u8> file, const string& name, TextureResult& r) {
    if (file.size() < sizeof(TextureHeader)) { r.error = "damaged texture " + name; return false; } memcpy(&r.header, file.data(), sizeof r.header); const TextureHeader& h = r.header; if (h.magic != kTextureMagic) { r.error = "not a cooked texture: " + name; return false; }
    DXGI_FORMAT f = DXGI_FORMAT(h.format); vector<rhi::MipData> mips; const u8* p = file.data() + h.dataOffset; const bool bc = rhi::isBlockCompressed(f); u32 skip = 0; if (r.limit) for (u32 i = 1; i < h.mips && max(h.width, h.height) >> skip > r.limit; i++) { const u32 w = h.width >> i, hh = h.height >> i; if (!w || !hh || (bc && (w % 4 || hh % 4))) break; skip = i; }
    r.tex = rhi::createTexture({.width = max(h.width >> skip, 1u), .height = max(h.height >> skip, 1u), .mips = h.mips - skip, .format = f, .name = name.c_str()});
    for (u32 i = 0; i < h.mips; i++) { u32 w = max(h.width >> i, 1u), hh = max(h.height >> i, 1u); if (bc) { w = (w + 3) / 4; hh = (hh + 3) / 4; } u32 pitch = w * rhi::bytesPerBlock(f); if (p + size_t(pitch) * hh > file.data() + file.size()) { r.error = "truncated texture " + name; rhi::destroy(r.tex); return false; } if (i >= skip) mips.push_back({p, pitch, hh}); p += size_t(pitch) * hh; }
    r.ticket = rhi::uploadTextureAsync(r.tex, mips); rhi::flushUploads(); return true;
}
void finishModel(ModelResult& r) {
    if (r.ok) { r.buffer = rhi::createBuffer({.size = max<u64>(r.data.geometry.size(), 16), .name = "model"}); r.ticket = r.data.geometry.empty() ? 0 : rhi::uploadBufferAsync(r.buffer, 0, r.data.geometry.data(), r.data.geometry.size()); rhi::flushUploads(); vector<u8>().swap(r.data.geometry); }
    std::lock_guard l(m.mutex); m.doneModels.push_back(std::move(r));
}
void loadModelAsync(ModelAsset* a) {
    a->loading = true; m.inFlight++; string path = a->path; if (path.rfind("core:", 0) != 0) { a->sourceTime = fs::modifiedTime(sourcePath(path)); a->importTime = fs::modifiedTime(sourcePath(path) + ".import"); }
    jobs::background([a, path] { ModelResult r{a, false}; string file; if (ensureCookedModel(path, file, r.error)) { if (!m.cfg.packaged) r.files = readFileList(file); r.ok = readModel(file, r.data); if (!r.ok) { fs::recycle(file); if (ensureCookedModel(path, file, r.error)) r.ok = readModel(file, r.data); if (!r.ok && r.error.empty()) r.error = "damaged cache file for " + path; } } finishModel(r); });
}
void loadTextureAsync(TextureAsset* a) {
    m.inFlight++; string path = a->path; TextureUsage u = a->usage; const u32 limit = a->exact ? 0 : m.textureLimit.load(); if (path[0] != '@') a->sourceTime = fs::modifiedTime(sourcePath(path));
    jobs::background([a, path, u, limit] { TextureResult r{a, false}; r.limit = limit; if (video::isVideo(path)) { r.ok = video::open(path, r.tex, r.ticket, r.error); std::lock_guard l(m.mutex); m.doneTextures.push_back(std::move(r)); return; } string file; if (ensureCookedTexture(path, u, file, r.error)) { fs::MappedFile f; if (f.open(file)) { u32 magic = 0; if (f.size() > 4) memcpy(&magic, f.data(), 4); if (magic == kTextureMagic) r.ok = uploadTexture({f.data(), f.size()}, path, r); else { // a finished game: packed, or a picture that becomes a texture now
        f.close(); vector<u8> b; Image img; if (!fs::readFile(file, b)) r.error = "damaged texture " + path; else if (b.size() > 4 && !memcmp(b.data(), &kTextureMagic, 4)) r.ok = uploadTexture(b, path, r); else if (decodeImage(b, ".jpg", img, r.error)) r.ok = uploadTexture(cookTexture(img, u, 4096, true), path, r); } } else r.error = "cannot open " + file; } std::lock_guard l(m.mutex); m.doneTextures.push_back(std::move(r)); });
}
void uploadMaterial(MaterialAsset* a) {
    const MaterialDesc& d = a->desc; gpu::Material g{}; g.baseColor = d.baseColor; float3 e = d.emissive * (d.emissiveStrength / 1000.f); /* authored in nits */ g.emissiveR = e.x; g.emissiveG = e.y; g.emissiveB = e.z; g.alphaCutoff = d.alphaCutoff; g.metallic = d.metallic; g.roughness = d.roughness; g.normalScale = d.normalScale; g.transmission = d.transmission;
    g.ior = max(d.ior, 1.f); g.clearcoat = d.clearcoat; g.clearcoatRoughness = d.clearcoatRoughness; g.uvScaleX = d.uvScale.x; g.uvScaleY = d.uvScale.y; g.uvOffsetX = d.uvOffset.x; g.uvOffsetY = d.uvOffset.y; g.attenuationR = d.attenuation.x; g.attenuationG = d.attenuation.y; g.attenuationB = d.attenuation.z;
    auto tex = [&](u32 i) { TextureAsset* t = a->textures[i]; if (!t || t->state != AssetState::Ready) return NO_INDEX; if (g.lodOffset == 0) g.lodOffset = t->lodOffset; return t->tex.srv; }; g.texBase = tex(0); g.texNormal = tex(1); g.texOrm = tex(2); g.texEmissive = tex(3);
    a->flags = (d.alphaMode == 1 ? MAT_ALPHA_MASK : d.alphaMode == 2 ? MAT_ALPHA_BLEND : 0) | (d.doubleSided ? MAT_DOUBLE_SIDED : 0) | (d.transmission > 0 ? MAT_TRANSMISSIVE : 0) | (d.transmission > .9f && d.metallic < .1f && min(d.baseColor.x, min(d.baseColor.y, d.baseColor.z)) > .9f && d.emissiveStrength * max(d.emissive.x, max(d.emissive.y, d.emissive.z)) <= 0 ? MAT_CLEAR : 0) | (d.unlit ? MAT_UNLIT : 0) | (d.alphaMode == 2 && !a->textures[0] && d.shader.empty() && !d.unlit && d.transmission <= 0 ? MAT_VEIL : 0);
    if (!d.shader.empty()) { // project shader: its id goes into the flags, its parameters into a table of their own
        const custom::Shader* h = custom::get(d.shader); if (h->error.empty()) {
            if (h->alpha) { a->flags |= MAT_CUSTOM_ALPHA; if (d.alphaMode == 0) a->flags |= MAT_ALPHA_MASK; } if (h->vertex) a->flags |= MAT_CUSTOM_VERTEX; a->flags |= h->id << 16; g_params.resizeDense(a->id + 1); ParamBlock& b = g_params.edit(a->id); size_t k = 0; for (auto& name : d.params.keys()) if (std::none_of(h->params.begin(), h->params.end(), [&](auto& p) { return p.name == name; })) CORE_WARN("material %s: %s has no parameter %s", a->path.c_str(), h->path.c_str(), name.c_str());
            for (auto& p : h->params) { const Json& v = d.params.has(p.name) ? d.params[p.name] : p.def; if (p.type >= custom::Type::Texture) { TextureAsset* t = k < a->extra.size() ? a->extra[k] : nullptr; k++; b.v[p.offset] = t && t->state == AssetState::Ready ? t->tex.srv : NO_INDEX; } else if (p.type == custom::Type::Int) b.v[p.offset] = u32(v.i()); else { const u32 n = p.type == custom::Type::Color ? 3 : u32(p.type) + 1; for (u32 i = 0; i < n; i++) { f32 x = v.isNumber() ? v.f() : v[size_t(i)].f(); if (p.lo > -1e29f) x = clamp(x, p.lo, p.hi); memcpy(&b.v[p.offset + i], &x, 4); } } }
        } else { g.baseColor = {1, 0, 1, 1}; g.texBase = NO_INDEX; } }
    g.flags = a->flags; if ((g.flags ^ g_materials[a->id].flags) & (MAT_NONOPAQUE | MAT_CUSTOM_VERTEX | MAT_CLEAR | MAT_VEIL)) g_materialFlagsVersion++; const gpu::Material& o = g_materials[a->id]; if (memcmp(&o.baseColor, &g.baseColor, sizeof o.baseColor) || o.emissiveR != g.emissiveR || o.emissiveG != g.emissiveG || o.emissiveB != g.emissiveB) g_materialLook++; if (max(e.x, max(e.y, e.z)) > 0 || max(o.emissiveR, max(o.emissiveG, o.emissiveB)) > 0) g_emissiveVersion++; g_materials.edit(a->id) = g;
}
void bindMaterial(MaterialAsset* a) { struct Guard { bool was = std::exchange(m.binding, true); ~Guard() { m.binding = was; } } guard; a->asleep = false; const string* p[4] = {&a->desc.baseTexture, &a->desc.normalTexture, &a->desc.ormTexture, &a->desc.emissiveTexture}; const TextureUsage u[4] = {TextureUsage::Color, TextureUsage::Normal, TextureUsage::Linear, TextureUsage::Color}; for (int i = 0; i < 4; i++) a->textures[i] = p[i]->empty() ? nullptr : texture(*p[i], u[i]);
    a->extra.clear(); if (!a->desc.shader.empty()) for (auto& q : custom::get(a->desc.shader)->params) if (q.type >= custom::Type::Texture) { const string t = a->desc.params.has(q.name) ? a->desc.params[q.name].str() : q.def.str(); a->extra.push_back(t.empty() ? nullptr : texture(t, q.type == custom::Type::Texture ? TextureUsage::Color : q.type == custom::Type::NormalMap ? TextureUsage::Normal : TextureUsage::Linear)); } uploadMaterial(a); }
void releaseModelGpu(ModelAsset* a) {
    for (size_t i = 0; i < a->lods.size(); i++) for (auto& l : a->lods[i]) { if (l.blas.va) releaseBlas(l.blas); g_meshes.free(l.mesh, 1); if (l.shadow != ~0u) g_meshes.free(l.shadow, 1); } for (auto [at, n] : a->geometryRanges) g_geometries.free(at, n);
    for (MaterialAsset* q : a->materials) { g_materials.free(q->id, 1); std::erase_if(m.embedded, [&](auto& p) { return p.get() == q; }); } a->lods.clear(); a->geometryRanges.clear(); a->materials.clear(); rhi::destroy(a->buffer);
}
void publish(ModelResult& r) {
    ModelAsset* a = r.asset; a->loading = false; if (!r.ok) { a->error = r.error; if (a->state != AssetState::Ready) a->state = AssetState::Failed; CORE_ERROR("model %s: %s", a->path.c_str(), r.error.c_str()); m.changed.push_back(a); return; }
    if (a->state == AssetState::Ready) releaseModelGpu(a); a->files = std::move(r.files); a->data = std::move(r.data); a->buffer = std::move(r.buffer); r.buffer = {}; a->error.clear();
    for (auto& d : a->data.materials) { auto q = std::make_unique<MaterialAsset>(); q->path = a->path + "#" + d.name; q->desc = d; q->embedded = true; q->id = g_materials.alloc(1); bindMaterial(q.get()); a->materials.push_back(q.get()); m.embedded.push_back(std::move(q)); }
    for (auto& me : a->data.meshes) {
        u32 base = g_geometries.alloc(u32(me.geometries.size())); a->geometryRanges.push_back({base, u32(me.geometries.size())});
        for (u32 i = 0; i < me.geometries.size(); i++) { auto& s = me.geometries[i]; gpu::Geometry g{}; g.vertexBuffer = g.indexBuffer = a->buffer.srv; g.positionOffset = s.positionOffset; g.attribOffset = s.attribOffset; g.prevPositionOffset = NO_INDEX; g.indexOffset = s.indexOffset; g.submesh = s.submesh; g.triangleCount = s.indexCount / 3; g.loose = s.loose; g.material = a->materials[min<size_t>(s.material, a->materials.size() - 1)]->id; g_geometries.edit(base + i) = g; }
        vector<ModelLodGpu> lods; auto mesh = [&](const ModelLod& l, const ModelLod& ray, u32 shadow) { const u32 id = g_meshes.alloc(1); gpu::Mesh g{}; g.sphere = me.sphere; g.buffer = a->buffer.srv; g.meshletOffset = l.meshletOffset; g.meshletCount = l.meshletCount; g.meshletVertexOffset = l.meshletVertexOffset; g.meshletTriangleOffset = l.meshletTriangleOffset; g.geometryOffset = base + l.firstGeometry; g.rayGeometryOffset = base + ray.firstGeometry; g.geometryCount = l.geometryCount; g.shadowMesh = shadow; g_meshes.edit(id) = g; return id; }; for (u32 l = 0; l < me.lods.size(); l++) { ModelLodGpu q; if (!me.rays.empty()) q.shadow = mesh(me.rays[l], me.rays[l], NO_INDEX); q.mesh = mesh(me.lods[l], me.ray(l), q.shadow); lods.push_back(q); } a->lods.push_back(std::move(lods));
    }
    a->state = AssetState::Ready; a->asleep = false; a->version++; m.changed.push_back(a);
}
void publish(TextureResult& r) {
    TextureAsset* a = r.asset; if (!r.ok) { a->error = r.error; if (a->state != AssetState::Ready) a->state = AssetState::Failed; CORE_ERROR("texture %s: %s", a->path.c_str(), r.error.c_str()); return; }
    rhi::destroy(a->tex); a->tex = std::move(r.tex); r.tex = {}; a->alpha = r.header.flags & 1; memcpy(&a->average, r.header.average, 16); a->fullSize = max(r.header.width, r.header.height); a->asleep = false; a->lodOffset = .5f * std::log2(max(f32(a->tex.width) * f32(a->tex.height), 1.f)); a->state = AssetState::Ready; a->version++;
    auto refresh = [&](MaterialAsset* q) { for (auto* t : q->textures) if (t == a) { uploadMaterial(q); return; } for (auto* t : q->extra) if (t == a) { uploadMaterial(q); return; } }; for (auto& [k, v] : m.materials) refresh(v.get()); for (auto& v : m.embedded) refresh(v.get());
}
void loadMaterialFile(MaterialAsset* a) { string e; Json j = Json::load(sourcePath(a->path), &e); a->sourceTime = fs::modifiedTime(sourcePath(a->path)); a->missing = !j.isObject(); a->desc = {}; if (a->missing) { CORE_ERROR("material %s: %s", a->path.c_str(), e.empty() ? "cannot be read" : e.c_str()); a->desc.baseColor = {1, 0, 1, 1}; } else componentFromJson(materialType(), &a->desc, j); a->desc.name = fs::stem(a->path); bindMaterial(a); a->version++; }
} // namespace

const ComponentType& materialType() {
    static ComponentType t = [] { using CoreSelf = MaterialDesc; ComponentType c = detail::describe<MaterialDesc>("Material", {CORE_FIELD(baseColor, AsColor{}), CORE_FIELD(baseTexture, AssetKind{"texture"}), CORE_FIELD(metallic, Range{0, 1}), CORE_FIELD(roughness, Range{0, 1}), CORE_FIELD(ormTexture, AssetKind{"texture"}, Tip{"R occlusion, G roughness, B metallic"}), CORE_FIELD(normalTexture, AssetKind{"texture"}), CORE_FIELD(normalScale, Range{0, 4}), CORE_FIELD(emissive, AsColor{}), CORE_FIELD(emissiveStrength, Min{0}, Step{10}, Tip{"nits (candela per square metre)"}), CORE_FIELD(emissiveTexture, AssetKind{"texture"}),
        CORE_FIELD(transmission, Range{0, 1}, Tip{"glass and water"}), CORE_FIELD(ior, Range{1, 2.5f}), CORE_FIELD(attenuation, Min{0}, Step{0.05f}, Tip{"absorption per metre inside the material"}), CORE_FIELD(clearcoat, Range{0, 1}), CORE_FIELD(clearcoatRoughness, Range{0, 1}), CORE_FIELD(alphaMode, Options{{"Opaque", "Mask", "Blend"}}), CORE_FIELD(alphaCutoff, Range{0, 1}), CORE_FIELD(doubleSided), CORE_FIELD(unlit), CORE_FIELD(uvScale), CORE_FIELD(uvOffset), CORE_FIELD(shader, AssetKind{"shader"}, Tip{"project shader (.hlsl) or core:<name>; asset.info on it lists the parameters"}), CORE_FIELD(params, Tip{"values for the parameters of the shader"})}); return c; }();
    return t;
}
void init(const Config& c) { m.cfg = c; fs::createDirectories(fs::join(c.cacheDir, "textures")); if (c.packaged) m.manifest = Json::load(fs::join(c.projectDir, "manifest.json")); custom::init(c.projectDir, c.packaged ? &m.manifest["shaders"] : nullptr); }
void shutdown() {
    jobs::backgroundWait(); if (!m.cfg.packaged && !m.cfg.cacheDir.empty()) cleanCache(m.cfg.cacheDir); /* at the end: what was needed this time is marked by now */ for (auto& r : m.doneModels) rhi::destroy(r.buffer); for (auto& r : m.doneTextures) rhi::destroy(r.tex); m.doneModels.clear(); m.doneTextures.clear(); m.inFlight = 0;
    for (auto& [k, a] : m.models) if (a->state == AssetState::Ready) releaseModelGpu(a.get()); for (auto& [k, a] : m.textures) rhi::destroy(a->tex); m.live.clear(); m.models.clear(); m.textures.clear(); m.materials.clear(); m.embedded.clear(); m.changed.clear(); g_meshes.shutdown(); g_geometries.shutdown(); g_materials.shutdown(); g_params.shutdown(); custom::shutdown();
}
const Config& config() { return m.cfg; }
string sourcePath(string_view p) { return p.size() > 1 && p[1] == ':' ? string(p) : fs::join(m.cfg.projectDir, p); }
ModelAsset* model(string_view p) { auto& a = m.models[string(p)]; if (!a) { a = std::make_unique<ModelAsset>(); a->path = p; if (p.rfind("mem:", 0) != 0) loadModelAsync(a.get()); } else if (a->asleep && p.rfind("mem:", 0) != 0) { a->asleep = false; loadModelAsync(a.get()); } a->touched = m.now; return a.get(); }
TextureAsset* texture(string_view p, TextureUsage u) { if ((u == TextureUsage::Exact || u == TextureUsage::Sprite) && p.rfind("mem:", 0) == 0) u = TextureUsage::Color; /* a picture that the game draws is one and the same for a sprite and for a wall */ auto& a = m.textures[format("%.*s|%d", int(p.size()), p.data(), int(u))]; if (!a) { a = std::make_unique<TextureAsset>(); a->path = p; a->usage = u; a->exact = !m.binding; if (p.rfind("mem:", 0) != 0) loadTextureAsync(a.get()); } else { const bool grow = !m.binding && !a->exact && a->state == AssetState::Ready && max(a->tex.width, a->tex.height) < a->fullSize; if (!m.binding) a->exact = true; if ((a->asleep || grow) && p.rfind("mem:", 0) != 0) { a->asleep = false; loadTextureAsync(a.get()); } } a->touched = m.now; return a.get(); }
MaterialAsset* material(string_view p) { auto& a = m.materials[string(p)]; if (!a) { a = std::make_unique<MaterialAsset>(); a->path = p; a->id = g_materials.alloc(1); if (p.rfind("mem:", 0) != 0) loadMaterialFile(a.get()); else uploadMaterial(a.get()); } else if (a->asleep) bindMaterial(a.get()); a->touched = m.now; return a.get(); }
void setMaterial(MaterialAsset* a, const MaterialDesc& d) { a->desc = d; u32 f = a->flags; bindMaterial(a); if (f != a->flags) a->version++; }
bool saveMaterial(string_view p, const MaterialDesc& d) { bool ok = componentToJson(materialType(), &d).save(sourcePath(p)); if (auto it = m.materials.find(string(p)); it != m.materials.end()) { it->second->sourceTime = fs::modifiedTime(sourcePath(p)); it->second->missing = false; setMaterial(it->second.get(), d); } return ok; }
ModelAsset* buildModel(string_view name, ImportScene s) {
    ModelAsset* a = model("mem:" + string(name)); m.inFlight++; a->loading = true; auto sp = std::make_shared<ImportScene>(std::move(s));
    jobs::background([a, sp] { ModelResult r{a, false}; r.ok = cookModel(*sp, "", m.cfg.cacheDir, r.data, r.error); finishModel(r); }); return a;
}
ModelAsset* buildModel(string_view name, std::function<ImportScene()> make, u64 key) {
    ModelAsset* a = model("mem:" + string(name)); if (key && a->content == key && a->state == AssetState::Ready && !a->loading) { m.changed.push_back(a); return a; } a->content = key; m.inFlight++; a->loading = true;
    jobs::background([a, make = std::move(make), key] { ModelResult r{a, false}; string file; if (key) { file = fs::join(m.cfg.packaged ? fs::localAppData() + "/ground" : m.cfg.cacheDir, format("%016llx.cmodel", hashCombine(key, kImportVersion))); if (fs::exists(file) && readModel(file, r.data)) { used(file); r.ok = true; finishModel(r); return; } }
        ImportScene s = make(); r.ok = cookModel(s, "", m.cfg.cacheDir, r.data, r.error); if (r.ok && key) { if (m.cfg.packaged) fs::createDirectories(fs::parent(file)); writeModel(file, r.data); } finishModel(r); }); return a;
}
TextureAsset* buildTexture(string_view name, Image img, TextureUsage u) {
    TextureAsset* a = texture("mem:" + string(name), u); m.inFlight++; auto sp = std::make_shared<Image>(std::move(img)); jobs::background([a, sp, u] { TextureResult r{a, false}; vector<u8> b = cookTexture(*sp, u); r.ok = uploadTexture(b, a->path, r); std::lock_guard l(m.mutex); m.doneTextures.push_back(std::move(r)); }); return a;
}
static u16 half(f32 v) { u32 b; memcpy(&b, &v, 4); const u32 s = b >> 16 & 0x8000; const i32 e = i32(b >> 23 & 255) - 112; if (e <= 0) return u16(s); if (e >= 31) return u16(s | 0x7BFF); return u16(s | u32(e) << 10 | (b >> 13 & 0x3FF)); }
static DXGI_FORMAT liveFormat(u32 size) { return size == 8 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; }
static TextureAsset* updateLive(string_view name, u32 w, u32 h, const void* t, size_t count, u32 size) {
    TextureAsset* a = texture("mem:" + string(name), size == 8 ? TextureUsage::Linear : TextureUsage::Color); if (!w || !h || count < size_t(w) * h) { CORE_WARN("updateTexture %s: %zu texels for %ux%u", a->path.c_str(), count, w, h); return a; }
    Live& l = m.live[a]; const bool make = l.w != w || l.h != h || l.size != size; l.w = w; l.h = h; l.size = size; l.px.resize(size_t(w) * h * size); if (size == 8) { const f32* s = static_cast<const f32*>(t); u16* o = reinterpret_cast<u16*>(l.px.data()); for (size_t i = 0, n = size_t(w) * h * 4; i < n; i++) o[i] = half(s[i]); } else memcpy(l.px.data(), t, l.px.size()); l.fresh = true; if (!make) return a;
    TextureResult r{a, true}; r.tex = rhi::createTexture({.width = w, .height = h, .format = liveFormat(size), .name = "live"}); r.header = {}; r.header.width = w; r.header.height = h; const rhi::MipData d{l.px.data(), w * size, h}; r.ticket = rhi::uploadTextureAsync(r.tex, {&d, 1}); rhi::flushUploads(); m.inFlight++; std::lock_guard g(m.mutex); m.doneTextures.push_back(std::move(r)); return a;
}
TextureAsset* updateTexture(string_view n, u32 w, u32 h, span<const float4> t) { return updateLive(n, w, h, t.data(), t.size(), 8); } TextureAsset* updateTexture(string_view n, u32 w, u32 h, span<const u32> t) { return updateLive(n, w, h, t.data(), t.size(), 4); }
void uploadUpdates(rhi::Cmd& b) {
    for (auto& [a, l] : m.live) { if (!l.fresh || a->state != AssetState::Ready || a->tex.width != l.w || a->tex.height != l.h) continue; l.fresh = false; const u32 row = l.w * l.size, pitch = (row + 255) & ~255u; rhi::UploadSlice s = rhi::allocUpload(u64(pitch) * l.h, 512); for (u32 y = 0; y < l.h; y++) memcpy(static_cast<u8*>(s.cpu) + size_t(y) * pitch, l.px.data() + size_t(y) * row, row);
        b.transition(a->tex, D3D12_RESOURCE_STATE_COPY_DEST); b.flush(); D3D12_TEXTURE_COPY_LOCATION d{a->tex.res.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, q{s.res, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; q.PlacedFootprint = {s.offset, {liveFormat(l.size), l.w, l.h, 1, pitch}}; b.list->CopyTextureRegion(&d, 0, 0, 0, &q, nullptr); b.transition(a->tex, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); b.flush(); }
}
MaterialAsset* buildMaterial(string_view name, const MaterialDesc& d) { MaterialAsset* a = material("mem:" + string(name)); setMaterial(a, d); return a; }
void pump() {
    m.now = timeSeconds();
    vector<ModelResult> dm; vector<TextureResult> dt; { std::lock_guard l(m.mutex);
        for (size_t i = 0; i < m.doneModels.size();) if (!m.doneModels[i].ok || rhi::uploadDone(m.doneModels[i].ticket)) { dm.push_back(std::move(m.doneModels[i])); m.doneModels.erase(m.doneModels.begin() + i); } else i++;
        for (size_t i = 0; i < m.doneTextures.size();) if (!m.doneTextures[i].ok || rhi::uploadDone(m.doneTextures[i].ticket)) { dt.push_back(std::move(m.doneTextures[i])); m.doneTextures.erase(m.doneTextures.begin() + i); } else i++; }
    custom::update(false, m.inFlight > 0); for (auto& r : dm) { publish(r); m.inFlight--; } for (auto& r : dt) { publish(r); m.inFlight--; }
}
u32 pending() { return m.inFlight + custom::pending(); }
string importing() { std::lock_guard l(m.mutex); return m.inFlight && timeSeconds() - m.importStart < 20 ? m.importing : string(); }
void waitAll() { while (m.inFlight) { rhi::flushUploads(); pump(); if (m.inFlight) std::this_thread::sleep_for(std::chrono::milliseconds(1)); } }
static u64 bytesOf(const rhi::Texture& t) { if (!t) return 0; u64 n = 0; const bool bc = rhi::isBlockCompressed(t.format); for (u32 i = 0; i < t.mips; i++) { u32 w = max(t.width >> i, 1u), h = max(t.height >> i, 1u); if (bc) { w = (w + 3) / 4; h = (h + 3) / 4; } n += u64(w) * h * rhi::bytesPerBlock(t.format); } return n; }
MemoryUse memoryUse() { MemoryUse r; r.textureLimit = m.textureLimit; for (auto& [k, a] : m.models) if (a->asleep) r.asleep++; else if (a->state == AssetState::Ready) { r.modelCount++; r.models += a->buffer.size; } for (auto& [k, a] : m.textures) if (a->asleep) r.asleep++; else if (a->state == AssetState::Ready) { r.textureCount++; r.textures += bytesOf(a->tex); } return r; }
u64 release(const std::function<bool(const string&)>& inUse, f32 idle, u64 want) {
    u64 freed = 0; const f64 old = m.now - idle; const auto terrain = [](const string& p) { return p.rfind("mem:terrain/", 0) == 0; }; vector<ModelAsset*> v; // the ones that were not needed for the longest time go first
    for (auto& [k, a] : m.models) if (a->state == AssetState::Ready && !a->loading && !a->asleep && a->touched <= old && (k.rfind("mem:", 0) != 0 || terrain(k)) && !inUse(k)) v.push_back(a.get()); std::sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->touched < b->touched; });
    for (ModelAsset* a : v) { if (freed >= want) return freed; freed += a->buffer.size; for (auto& me : a->lods) for (auto& l : me) freed += l.blas.size; releaseModelGpu(a); a->data = {}; a->state = AssetState::Loading; a->asleep = true; a->version++; }
    std::unordered_set<const TextureAsset*> live; auto keep = [&](const MaterialAsset* q) { for (auto* t : q->textures) live.insert(t); for (auto* t : q->extra) live.insert(t); }; for (auto& q : m.embedded) keep(q.get()); vector<MaterialAsset*> idleMaterials;
    for (auto& [k, q] : m.materials) if (q->touched > old || (k.rfind("mem:", 0) == 0 && !terrain(k)) || inUse(k)) keep(q.get()); else idleMaterials.push_back(q.get());
    vector<TextureAsset*> t; std::unordered_set<const TextureAsset*> gone; for (auto& [k, a] : m.textures) if (a->state == AssetState::Ready && !a->asleep && a->touched <= old && !live.count(a.get()) && (a->path.rfind("mem:", 0) != 0 || terrain(a->path)) && !video::isVideo(a->path) && !inUse(a->path)) t.push_back(a.get()); std::sort(t.begin(), t.end(), [](auto* a, auto* b) { return a->touched < b->touched; });
    for (TextureAsset* a : t) { if (freed >= want) break; freed += bytesOf(a->tex); rhi::destroy(a->tex); a->state = AssetState::Loading; a->asleep = true; a->version++; gone.insert(a); }
    for (MaterialAsset* q : idleMaterials) { bool lost = false; for (auto* x : q->textures) lost |= gone.count(x) != 0; for (auto* x : q->extra) lost |= gone.count(x) != 0; if (lost) { q->asleep = true; uploadMaterial(q); } } return freed;
}
void limitTextures(u32 size) {
    if (m.textureLimit == size) return; m.textureLimit = size; for (auto& [k, a] : m.textures) if (a->state == AssetState::Ready && !a->asleep && !a->exact && a->path.rfind("mem:", 0) != 0 && !video::isVideo(a->path)) { const u32 now = max(a->tex.width, a->tex.height), want = size ? min(size, a->fullSize) : a->fullSize; if (now > want || now * 2 <= want) loadTextureAsync(a.get()); }
}
u32 checkChanges() {
    if (m.cfg.packaged) return 0; u32 n = 0; auto newer = [&](const string& p, u64& t) { if (p[0] == '@' || p.rfind("core:", 0) == 0 || p.rfind("mem:", 0) == 0) return false; u64 now = fs::modifiedTime(sourcePath(p)); if (!now || now == t) return false; t = now; return true; };
    for (auto& [k, a] : m.models) if (!a->loading && !a->asleep && k.rfind("core:", 0) != 0 && k.rfind("mem:", 0) != 0 && (newer(a->path, a->sourceTime) || !filesUnchanged(a->files) || fs::modifiedTime(sourcePath(k) + ".import") != a->importTime)) { loadModelAsync(a.get()); n++; } for (auto& [k, a] : m.textures) if (a->state != AssetState::Loading && !a->asleep && newer(a->path, a->sourceTime)) { loadTextureAsync(a.get()); n++; } for (auto& [k, a] : m.materials) if (newer(a->path, a->sourceTime)) { loadMaterialFile(a.get()); n++; } if (custom::update(true)) for (auto& [k, a] : m.materials) if (!a->desc.shader.empty()) bindMaterial(a.get()); if (n) CORE_INFO("%u changed assets reloading", n); return n;
}
vector<ModelAsset*> takeChangedModels() { return std::exchange(m.changed, {}); }
bool readGeometry(string_view p, ModelData& out) { string file, e; if (!ensureCookedModel(string(p), file, e) || !readModel(file, out)) { CORE_ERROR("no collision geometry for %s: %s", string(p).c_str(), e.c_str()); return false; } return true; }
const char* kindOf(string_view p) {
    string e = fs::extension(p); if (p.rfind("core:", 0) == 0 || isModelExtension(e)) return "model"; if (e == ".mat") return "material"; if (e == ".hlsl") return "shader"; if (e == ".terrain") return "terrain"; if (e == ".scene") return "scene"; if (isImageExtension(e)) return "texture"; if (video::isVideo(p)) return "video"; if (e == ".wav" || e == ".mp3" || e == ".flac" || e == ".ogg") return "audio"; return "";
}
// Everything a finished game needs, as small as it gets. The packed forms stay in the cache of the project, so that the next build is quick
vector<PackJob> package(const vector<string>& models, const vector<std::pair<string, TextureUsage>>& textures, const string& out, std::shared_ptr<PackResult> r) {
    vector<PackJob> jobs; const string cooked = fs::join(out, "cooked"), cache = fs::join(m.cfg.cacheDir, "small"); fs::createDirectories(fs::join(cooked, "textures")); fs::createDirectories(cache);
    auto addTexture = [=](const string& file, const string& source, TextureUsage u, string& err) { // once each
        const string name = fs::fileName(file), to = fs::join(cooked, "textures/" + name), kept = fs::join(cache, name); { std::lock_guard l(r->mutex); if (!r->files.insert(to).second) return true; }
        if (!fs::exists(kept)) { vector<u8> b; if (!fs::readFile(file, b) || b.size() < sizeof(TextureHeader)) { err = "cannot read " + file; return false; } const vector<u8> s = smallTexture(source, u, b); if (!fs::writeFile(kept, s.data(), s.size())) { err = "cannot write " + kept; return false; } } if (!fs::copyFile(kept, to)) { err = "cannot write " + to; return false; } return true;
    };
    for (auto& p : models) if (p.rfind("mem:", 0) != 0) jobs.push_back({p, [=](string& err) {
        string f; if (!ensureCookedModel(p, f, err)) return false; ModelData d; if (!readModel(f, d)) { err = "cannot read " + f; return false; } for (auto& q : d.materials) for (auto* t : {&q.baseTexture, &q.normalTexture, &q.ormTexture, &q.emissiveTexture}) if (!t->empty() && !addTexture(cookedTexturePath(*t, TextureUsage::Color), "", TextureUsage::Color, err)) return false;
        const string kept = fs::join(cache, fs::fileName(f)); if (!fs::exists(kept)) { vector<u8> b; if (!fs::readFile(f, b)) return false; const vector<u8> s = fs::pack(b); if (!fs::writeFile(kept, s.data(), s.size())) return false; } if (!fs::copyFile(kept, fs::join(cooked, fs::fileName(f)))) return false; std::lock_guard l(r->mutex); r->models.set(p, fs::stem(f)); return true; }, .1f + f32(fs::fileSize(cookedModelPath(p))) / 4e7f});
    for (auto& [p, u] : textures) if (p.rfind("mem:", 0) != 0) jobs.push_back({p, [=, p = p, u = u](string& err) { string f; if (!ensureCookedTexture(p, u, f, err) || !addTexture(f, sourcePath(p), u, err)) return false; std::lock_guard l(r->mutex); r->textures.set(format("%s|%d", p.c_str(), int(u)), fs::stem(f)); return true; }});
    return jobs;
}
bool packageEnd(const string& out, const PackResult& r) { Json j = Json::object(); j.set("models", r.models).set("textures", r.textures).set("shaders", custom::package()); return j.save(fs::join(out, "manifest.json")); }
void syncTables(rhi::Cmd& c) { g_meshes.sync(c); g_geometries.sync(c); g_materials.sync(c); if (!g_params.empty()) g_params.sync(c); }
} // namespace core::assets
