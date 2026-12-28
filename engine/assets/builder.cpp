#include "assets/builder.h"
#include "assets/assets.h"

namespace core {
string MeshBuilder::build(string_view name) { ImportScene s; for (size_t i = 0; i < mesh.prims.size(); i++) { ImportMaterial m; m.desc.name = format("Material%zu", i); s.materials.push_back(m); if (mesh.prims[i].material < 0) mesh.prims[i].material = i32(i); } mesh.name = name; s.meshes.push_back(std::move(mesh)); s.parts.push_back({0}); mesh = {}; mesh.prims.resize(1); return assets::buildModel(name, std::move(s))->path; }
string buildMaterial(string_view n, const MaterialDesc& d) { return assets::buildMaterial(n, d)->path; }
string updateTexture(string_view n, u32 w, u32 h, span<const float4> t) { return assets::updateTexture(n, w, h, t)->path; } string updateTexture(string_view n, u32 w, u32 h, span<const u32> t) { return assets::updateTexture(n, w, h, t)->path; }
string buildTexture(string_view n, Image i, TextureUsage u) { return assets::buildTexture(n, std::move(i), u)->path; }
MaterialDesc materialDesc(string_view p) { return assets::material(p)->desc; }
void preload(string_view p) { string k = assets::kindOf(p); if (k == "model") assets::model(p); else if (k == "material") assets::material(p); else if (k == "texture") assets::texture(p, TextureUsage::Color); }
bool assetsLoaded() { return assets::pending() == 0; }
} // namespace core
