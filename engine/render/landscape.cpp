// Terrain chunks and scattered foliage of the render scene. Chunks far away are built from fewer samples, so memory follows what is near;
// foliage is generated in cells around the camera, always the same for the same seed, and never becomes entities.
#include "render/landscape.h"
#include "base/jobs.h"

namespace core {
using namespace assets;
// One piece of ground with a skirt that hides the gaps to coarser neighbours
static ImportScene chunkMesh(const vector<f32>& h, u32 w /* samples per side with a border of one */, u32 cells, f32 cell, float2 origin, f32 size) {
    ImportScene s; ImportMesh m; m.name = "terrain"; m.prims.resize(1); ImportPrimitive& p = m.prims[0]; p.material = 0; const u32 n = cells + 1, r = n + 2; auto H = [&](i32 x, i32 z) { return h[size_t(z + 1) * w + size_t(x + 1)]; }; const f32 drop = cell * 2.5f + .3f;
    for (i32 z = -1; z <= i32(n); z++) for (i32 x = -1; x <= i32(n); x++) { const i32 cx = clamp(x, 0, i32(cells)), cz = clamp(z, 0, i32(cells)); const bool skirt = cx != x || cz != z; const float3 a{origin.x + f32(cx) * cell, H(cx, cz) - (skirt ? drop : 0), origin.y + f32(cz) * cell}, nn = normalize(float3(H(cx - 1, cz) - H(cx + 1, cz), 2 * cell, H(cx, cz - 1) - H(cx, cz + 1))); p.positions.push_back(a); p.normals.push_back(nn); p.tangents.push_back(float4(normalize(float3(nn.y, -nn.x, 0)), -1)); p.uvs.push_back({a.x / size + .5f, a.z / size + .5f}); }
    for (u32 z = 0; z + 1 < r; z++) for (u32 x = 0; x + 1 < r; x++) { const u32 a = z * r + x, b = a + 1, c = a + r, d = c + 1; p.indices.insert(p.indices.end(), {a, c, d, a, d, b}); } // the diagonal of the physics height field
    s.materials.push_back({}); s.materials[0].desc.name = "ground"; s.materials[0].desc.roughness = .95f; s.materials[0].desc.baseColor = {.2f, .2f, .2f, 1}; s.meshes.push_back(std::move(m)); s.parts.push_back({0, -1, -1, mat4()}); return s;
}
MaterialAsset* natureMaterial(const string& model, const string& slot) { // core:grass and friends come with moving leaves
    if (model.rfind("core:", 0) != 0) return nullptr; const string k = model.substr(5, model.find_first_of("0123456789", 5) - 5); if (slot != "leaves" || (k != "grass" && k != "bush" && k != "tree" && k != "pine")) return nullptr; static hash_map<string, bool> made; const string name = "nature/" + k; MaterialAsset* a = material("mem:" + name); if (!a->desc.shader.empty()) return a;
    MaterialDesc d; d.name = k; d.shader = "core:foliage"; d.doubleSided = true; d.roughness = .65f; const bool grass = k == "grass"; d.baseColor = grass ? float4(.1f, .16f, .035f, 1) : k == "pine" ? float4(.035f, .08f, .028f, 1) : float4(.075f, .14f, .03f, 1); d.params.set("roots", grass ? .8f : 0.f).set("up", grass ? .75f : .25f).set("stiffness", grass ? .35f : k == "bush" ? 1.2f : k == "tree" ? 6.f : 9.f).set("dryness", grass ? .55f : .3f); return buildMaterial(name, d);
}
void Landscape::clear() { m_terrain.clear(); m_foliage.clear(); m_slots.clear(); m_free = {}; m_used = 0; m_count = 0; }
MaterialAsset* Landscape::groundMaterial(Entity e, const Terrain& c, const TerrainData& t, Ground& g) {
    MaterialAsset* src = c.material.path.empty() ? nullptr : material(c.material.path); const u32 v = src ? src->version : 0; if (g.material && g.materialVersion == v && g.materialPath == c.material.path && g.paintEdits == t.paintEdits) return g.material; const string& id = g.name;
    MaterialDesc d = src ? src->desc : MaterialDesc{}; if (d.shader.empty() && !src) d.shader = "core:terrain"; const custom::Param* splat = nullptr; if (!d.shader.empty()) for (auto& p : custom::get(d.shader)->params) if (p.name == "splat" && p.type >= custom::Type::Texture && (!d.params.has("splat") || d.params["splat"].str().empty())) splat = &p;
    if (splat) { d.params.set("splat", "mem:" + id + "/paint"); Image img; img.width = img.height = t.n - 1; img.pixels.resize(size_t(img.width) * img.height * 4); for (u32 z = 0; z < img.height; z++) memcpy(&img.pixels[size_t(z) * img.width * 4], &t.paint[size_t(z) * t.n * 4], size_t(img.width) * 4); buildTexture(id + "/paint", std::move(img), splat->type == custom::Type::Texture ? TextureUsage::Color : TextureUsage::Linear); } g.paintEdits = t.paintEdits;
    g.materialPath = c.material.path; g.material = buildMaterial(id + "/material", d); g.materialVersion = src ? src->version : 0; return g.material;
}
// Which chunks need another level or have been edited; at most a few per frame
bool Landscape::updateGround(World& w, float3 eye) {
    bool changed = std::erase_if(m_terrain, [&](auto& p) { return !w.valid(p.second.entity) || !w.has<Terrain>(p.second.entity); }) > 0; for (auto& [k, g] : m_terrain) g.seen = false;
    w.each<Terrain>([&](Entity e, Terrain& c) {
        auto t = terrain::get(c.data.path); Ground& g = m_terrain[e.id]; g.seen = true; g.entity = e; if (t->h.empty()) { if (!g.chunks.empty()) { g.chunks.clear(); changed = true; } return; } const u32 b = t->blocks(); const f32 cs = t->size / f32(b); if (g.data != t || g.chunks.size() != size_t(b) * b) {
            g.name.clear(); for (u32 n = 0; g.name.empty(); n++) { string s = format("terrain/%08x-%u", u32(hashString(c.data.path)), n); bool taken = false; for (auto& [k, o] : m_terrain) taken |= o.name == s; if (!taken) g.name = s; } /* the same terrain gets the same names in every scene: otherwise each time a scene is opened its pieces would stay in memory once more */
            g.data = t; g.chunks.assign(size_t(b) * b, {}); g.paintEdits = ~0u; changed = true; }
        groundMaterial(e, c, *t, g); const float3 q = eye - w.position(e); struct Want { f32 d; u32 i, level; }; static vector<Want> want; want.clear();
        for (u32 i = 0; i < g.chunks.size(); i++) {
            Chunk& k = g.chunks[i]; if (k.model && k.model->loading) continue; const f32 x0 = -t->size / 2 + f32(i % b) * cs, z0 = -t->size / 2 + f32(i / b) * cs, dx = max(max(x0 - q.x, q.x - x0 - cs), 0.f), dz = max(max(z0 - q.z, q.z - z0 - cs), 0.f), d = std::sqrt(dx * dx + dz * dz) * max(c.detail > 0 ? 1 / c.detail : 1.f, .01f);
            const f32 lv = std::log2(max(d / (cs * 2.5f), 1.f)); u32 level = u32(clamp(lv, 0.f, 4.f)); if (k.model && level != k.level && std::fabs(lv - (f32(max(level, u32(k.level))))) < .12f) level = k.level; if (!k.model || k.level != level || k.version != t->version[i]) want.push_back({d + (k.model ? 1e5f : 0.f), i, level});
        }
        std::sort(want.begin(), want.end(), [](auto& a, auto& b2) { return a.d < b2.d; }); const size_t limit = g.ready ? 6 : 64; for (size_t z = 0; z < want.size() && z < limit; z++) {
            const Want& v = want[z]; Chunk& k = g.chunks[v.i]; k.level = u8(v.level); k.version = t->version[v.i]; const u32 step = 1u << v.level, cells = TerrainData::kBlock / step, side = cells + 3; const i32 ox = i32(v.i % b * TerrainData::kBlock), oz = i32(v.i / b * TerrainData::kBlock); auto h = std::make_shared<vector<f32>>(size_t(side) * side); for (u32 y = 0; y < side; y++) for (u32 x = 0; x < side; x++) (*h)[size_t(y) * side + x] = t->at(ox + (i32(x) - 1) * i32(step), oz + (i32(y) - 1) * i32(step));
            const f32 cell = t->cell() * f32(step), size = t->size; const float2 origin{-size / 2 + f32(v.i % b) * cs, -size / 2 + f32(v.i / b) * cs}; k.model = buildModel(format("%s/%u", g.name.c_str(), v.i), [h, side, cells, cell, origin, size] { return chunkMesh(*h, side, cells, cell, origin, size); });
        } if (want.empty()) g.ready = true;
    });
    std::erase_if(m_terrain, [&](auto& p) { if (p.second.seen) return false; changed = true; return true; }); return changed;
}
// ---- foliage --------------------------------------------------------------------------------------------------------
u32 Landscape::alloc(u32 n) { u64 a = m_free.alloc(n); if (a == RangeAllocator::kNone) { const u32 old = u32(m_slots.size()), grow = max(max(4096u, old / 2), n); m_slots.resize(old + grow); m_free.release(old, grow); a = m_free.alloc(n); } m_used = max(m_used, u32(a) + n); m_count += n; return u32(a); }
void Landscape::drop(Cell& c, vector<u32>& dirty) { for (u32 i = 0; i < c.count; i++) { m_slots[c.first + i].model = nullptr; dirty.push_back(c.first + i); } if (c.count) { m_free.release(c.first, c.count); m_count -= c.count; } c.count = 0; }
void Landscape::fillCell(World& w, Plants& p, const Foliage& f, Cell& c, vector<u32>& dirty) {
    const TerrainData& t = *p.ground; static vector<Slot> found; static vector<PlantSpot> spots; found.clear(); spots.clear(); c.version = t.edits; c.paint = t.paintEdits; terrain::scatter(f, t, w.position(p.on), max(u32(p.variants.size()), 1u), {f32(c.x) * p.cell, f32(c.z) * p.cell}, {f32(c.x + 1) * p.cell, f32(c.z + 1) * p.cell}, spots);
    for (auto& s : spots) { const f32 k = s.scale; const float3 up = s.up, a = normalize(cross(up, float3(std::cos(s.turn), 0, std::sin(s.turn)))), b = cross(a, up); Slot q; q.world[0] = {a.x * k, up.x * k, b.x * k, s.position.x}; q.world[1] = {a.y * k, up.y * k, b.y * k, s.position.y}; q.world[2] = {a.z * k, up.z * k, b.z * k, s.position.z}; q.scale = k; q.variant = u16(s.variant); q.fade = s.fade; q.phase = u8(s.phase % kPhases); q.plants = p.entity.id; for (u32 z = 0; z < p.parts[s.variant]; z++) { q.part = u16(z); found.push_back(q); } }
    if (found.size() != c.count) { drop(c, dirty); if (!found.empty()) { c.first = alloc(u32(found.size())); c.count = u32(found.size()); } } for (u32 i = 0; i < c.count; i++) m_slots[c.first + i] = found[i]; c.ring = 0xFF;
}
bool Landscape::updateFoliage(World& w, float3 eye, vector<u32>& dirty) {
    auto measure = [&](Slot& s) { s.distance = length(float3(s.world[0].w - eye.x, s.world[1].w - eye.y, s.world[2].w - eye.z)); s.step = u8(min(std::log2(1 + s.distance * .5f) * 5, 250.f)); };
    bool changed = false; for (auto& [k, p] : m_foliage) p.seen = false; int budget = 48; Entity ground; w.each<Terrain>([&](Entity e, Terrain&) { if (!ground) ground = e; });
    w.each<Foliage>([&](Entity e, Foliage& f) {
        if (!w.visible(e) || f.density <= 0 || f.models.empty()) return; Entity on = e; while (on && !w.has<Terrain>(on)) on = w.parent(on); if (!on) on = ground; if (!on) return; auto t = terrain::get(w.get<Terrain>(on)->data.path); if (t->h.empty()) return; Plants& p = m_foliage[e.id]; p.seen = true;
        const u64 key = hashCombine(hashBytes(&f.density, sizeof(Foliage) - offsetof(Foliage, density)), f.models.size() * 31 + u64(on.id)); u64 k2 = key; for (auto& m : f.models) k2 = hashCombine(k2, hashBytes(m.path.data(), m.path.size())); const float3 at = w.position(on); k2 = hashCombine(k2, hashBytes(&at, 12)); bool loading = false; for (auto& m : f.models) { ModelAsset* a = model(m.path); loading |= a->state == AssetState::Loading; k2 = hashCombine(k2, a->version + a->data.parts.size() * 1000); } if (loading) { p.waiting = true; return; }
        if (p.key != k2 || p.ground != t) { for (auto& [q, c] : p.cells) drop(c, dirty); p.cells.clear(); p.key = k2; p.ground = t; p.entity = e; p.on = on; p.variants.clear(); p.parts.clear(); for (auto& m : f.models) { p.variants.push_back(m.path); p.parts.push_back(u32(model(m.path)->data.parts.size())); } p.cell = clamp(f.radius / 7, 6.f, 200.f); p.radius = f.radius; changed = true; }
        const float3 q = eye - at; const i32 cx = i32(std::floor(q.x / p.cell)), cz = i32(std::floor(q.z / p.cell)), r = i32(std::ceil(f.radius / p.cell)); auto dist = [&](i32 x, i32 z) { const f32 dx = max(max(f32(x) * p.cell - q.x, q.x - f32(x + 1) * p.cell), 0.f), dz = max(max(f32(z) * p.cell - q.z, q.z - f32(z + 1) * p.cell), 0.f); return std::sqrt(dx * dx + dz * dz); };
        for (auto it = p.cells.begin(); it != p.cells.end();) { if (dist(it->second.x, it->second.z) > f.radius * 1.15f) { drop(it->second, dirty); it = p.cells.erase(it); changed = true; } else ++it; }
        for (i32 ring = 0; ring <= r && budget > 0; ring++) for (i32 z = -ring; z <= ring && budget > 0; z++) for (i32 x = -ring; x <= ring && budget > 0; x++) { if (max(std::abs(x), std::abs(z)) != ring || dist(cx + x, cz + z) > f.radius) continue; const u64 id = u64(u32(cx + x)) << 32 | u32(cz + z); auto [it, fresh] = p.cells.try_emplace(id); Cell& c = it->second; if (!fresh && c.version == t->edits && c.paint == t->paintEdits) continue; c.x = cx + x; c.z = cz + z; fillCell(w, p, f, c, dirty); budget -= 1 + i32(c.count / 256); changed = true; }
        p.waiting = budget <= 0; for (auto& [id, c] : p.cells) { const f32 d = dist(c.x, c.z); c.distance = d; if (d < 60 && c.ring != 0xFF) for (u32 i = u32(rhi::frameIndex() & 7); i < c.count; i += 8) { Slot& s = m_slots[c.first + i]; const u8 was = s.step; if (measure(s); s.step != was) dirty.push_back(c.first + i); } /* every plant decides about its own level */ const u8 ring2 = u8(clamp(d / max(f.radius, 1.f) * 12, 0.f, 15.f)); if (c.ring == ring2 && !m_all) continue; c.ring = ring2; for (u32 i = 0; i < c.count; i++) { Slot& s = m_slots[c.first + i]; measure(s); s.shown = f32(ring2) / 12 < .55f + .45f * (f32(s.fade) / 255); s.model = s.variant < p.variants.size() ? &p : nullptr; dirty.push_back(c.first + i); } }
    });
    std::erase_if(m_foliage, [&](auto& p) { if (p.second.seen) return false; for (auto& [k, c] : p.second.cells) drop(c, dirty); changed = true; return true; }); m_all = false; if (!m_count) m_used = 0; return changed;
}
} // namespace core
