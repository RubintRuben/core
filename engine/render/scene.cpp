#include "render/scene.h"
#include "assets/custom.h"
#include "base/jobs.h"
#include "physics/physics.h"

namespace core {
using namespace assets; using rhi::Cmd;
#define AS_BUILD(d) D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{}

// ---- acceleration structure memory: 256 byte aligned blocks inside big buffers -----------------------------------------
namespace {
struct AccelPool {
    struct Page { rhi::Buffer buf; RangeAllocator free; }; vector<Page> pages; vector<std::pair<u64, AccelBlock>> dead; u64 used = 0;
    AccelBlock alloc(u64 size) {
        size = alignUp<u64>(size, 256); AccelBlock b; b.size = size; used += size;
        for (u32 i = 0;; i++) {
            if (i == pages.size()) { u64 n = max<u64>(size, 32ull << 20); pages.push_back({rhi::createBuffer({.size = n, .accel = true, .noViews = true, .name = "BLAS pool"}), {}}); pages.back().free.release(0, n); }
            u64 at = pages[i].free.alloc(size, 256); if (at != RangeAllocator::kNone) { b.page = i; b.offset = at; b.va = pages[i].buf.va + at; return b; }
        }
    }
    void release(AccelBlock& b) { if (b.va) { dead.push_back({rhi::frameIndex(), b}); used -= b.size; } b = {}; }
    void collect() { size_t n = 0; for (auto& d : dead) if (rhi::frameIndex() > d.first + rhi::kFrames) pages[d.second.page].free.release(d.second.offset, d.second.size); else dead[n++] = d; dead.resize(n); }
    void shutdown() { for (auto& p : pages) rhi::destroy(p.buf); pages.clear(); dead.clear(); used = 0; }
} s_pool;
u32 octPack16(float3 n) { f32 l = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z); f32 x = n.x / l, y = n.y / l; if (n.z < 0) { f32 a = (1 - std::fabs(y)) * (x >= 0 ? 1.f : -1.f), b = (1 - std::fabs(x)) * (y >= 0 ? 1.f : -1.f); x = a; y = b; } auto q = [](f32 v) { return u32(u16(i16(std::lround(clamp(v, -1.f, 1.f) * 32767)))); }; return q(x) | q(y) << 16; }
void setRows(float4 (&o)[3], const mat4& m) { o[0] = m.r[0]; o[1] = m.r[1]; o[2] = m.r[2]; }
void barrierAS(Cmd& c) { c.uav(nullptr); c.flush(); }
D3D12_RAYTRACING_GEOMETRY_DESC geometryDesc(D3D12_GPU_VIRTUAL_ADDRESS vb, D3D12_GPU_VIRTUAL_ADDRESS ib, const ModelGeometry& g, u32 posOffset, bool opaque) {
    D3D12_RAYTRACING_GEOMETRY_DESC d{}; d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES; d.Flags = opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
    d.Triangles.IndexBuffer = ib + g.indexOffset; d.Triangles.IndexCount = g.indexCount; d.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT; d.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; d.Triangles.VertexCount = g.vertexCount; d.Triangles.VertexBuffer = {vb + posOffset, 12}; return d;
}
} // namespace
void assets::releaseBlas(AccelBlock& b) { s_pool.release(b); }

RenderScene::RenderScene() { m_info = rhi::createBuffer({.size = 8 * 1024, .uav = true, .noViews = true, .name = "BLAS sizes"}); for (auto& b : m_infoRead) b = rhi::createBuffer({.size = 8 * 1024, .memory = rhi::Memory::Readback, .noViews = true, .name = "BLAS sizes readback"}); }
RenderScene::~RenderScene() {
    for (auto& i : m_inst) if (i.skin) { rhi::destroy(i.skin->buffer); s_pool.release(i.skin->blas); } for (rhi::Buffer* b : {&m_lightBuf, &m_aliasBuf, &m_info, &m_scratch, &m_tlas, &m_tlasDesc, &m_boneBuf}) rhi::destroy(*b); for (auto& b : m_infoRead) rhi::destroy(b); m_gpu.shutdown(); m_tables.shutdown(); s_pool.shutdown();
}
void RenderScene::setWorld(World* w) {
    if (!w) { for (u32 k = 0; k < m_head.size(); k++) while (m_head[k] != ~0u) { u32 i = m_head[k]; m_head[k] = m_inst[i].next; removeInstance(i); } m_poses.clear(); std::fill(m_entityModel.begin(), m_entityModel.end(), nullptr); m_queue.clear(); for (auto& c : m_compact) c.clear(); m_landscape.clear(); m_plants.clear(); m_slotCopy.clear(); m_slotsWaiting.clear(); m_movers.clear(); m_moverOf.clear(); m_copiesAsked.clear(); m_extBase = 0; } m_known.clear(); m_knownBulk = 0; m_loading = true; m_world = w; m_resync = w != nullptr; }

// ---- instances ------------------------------------------------------------------------------------------------------
const mat4& RenderScene::partMatrix(const Inst& in, mat4& tmp) {
    const ModelPart& p = in.model->data.parts[in.part]; const mat4& w = m_world->matrix(in.entity); if (in.skin) { if (!in.hidden) return w; tmp = w; tmp.r[0].w += in.offset.x; tmp.r[1].w += in.offset.y; tmp.r[2].w += in.offset.z; return tmp; }
    if (p.node >= 0) if (auto it = m_poses.find(in.entity.index()); it != m_poses.end() && size_t(p.node) < it->second.nodes.size()) { tmp = w * it->second.nodes[p.node]; return tmp; } tmp = w * p.transform; return tmp;
}
void RenderScene::setTransform(u32 i, bool teleport) {
    Inst& in = m_inst[i]; mat4 tmp; const mat4& w = partMatrix(in, tmp); gpu::Instance& g = m_gpu.edit(i); if (!teleport) { if (!in.moved) { in.moved = true; m_movedNow.push_back(i); memcpy(g.prevWorld, g.world, sizeof g.world); } }
    setRows(g.world, w); if (teleport) memcpy(g.prevWorld, g.world, sizeof g.world); g.maxScale = maxScale(w); 
    if (in.see) { // flat, with its size in the scene: a cube can be a pane as well
        const float3 e = in.model->data.meshes[in.mesh].bounds.hi - in.model->data.meshes[in.mesh].bounds.lo; float3 d; for (u32 k = 0; k < 3; k++) (&d.x)[k] = (&e.x)[k] * std::sqrt((&g.world[0].x)[k] * (&g.world[0].x)[k] + (&g.world[1].x)[k] * (&g.world[1].x)[k] + (&g.world[2].x)[k] * (&g.world[2].x)[k]);
        if (min(d.x, min(d.y, d.z)) < .08f * max(d.x, max(d.y, d.z))) { g.flags |= INST_PANE; m_panes = m_glass = true; } else g.flags &= ~u32(INST_PANE); }
    const float4& s = in.skin ? g_meshes[in.skin->mesh].sphere : in.model->data.meshes[in.mesh].sphere; in.center = transformPoint(w, s.xyz()); in.radius = s.w * g.maxScale; m_tlasDirty = m_changed = true;
}
void RenderScene::removeInstance(u32 i) {
    Inst& in = m_inst[i]; drop(in.kept); if (in.sharing != 0xFF) copyOf(in.mover * 16u + in.sharing).users--; if (in.copyOf != ~0u) copyOf(in.copyOf).skin = nullptr; if (in.table != ~0u) m_tables.free(in.table, in.tableCount); if (in.skin) { Skin& s = *in.skin; g_meshes.free(s.mesh, 2); g_geometries.free(s.geometry, s.geometryCount); s_pool.release(s.blas); rhi::destroy(s.buffer); std::erase(m_skinned, i); }
    u32 last = u32(m_inst.size()) - 1; if (i != last) { // swap the last instance into the hole and fix its links
        u32* l = &m_head[m_inst[last].entity.index()]; while (*l != last) l = &m_inst[*l].next; *l = i; m_inst[i] = std::move(m_inst[last]); if (m_inst[i].held > 0) m_held.push_back(i); if (m_inst[i].live > 0) m_live.push_back(i); m_gpu.edit(i) = m_gpu[last]; for (u32& k : m_skinned) if (k == last) k = i; if (m_inst[i].moved) m_movedNow.push_back(i); }
    m_inst.pop_back(); if (m_extBase) m_gpu.edit(last) = {}; m_tlasDirty = m_changed = m_meshLightsDirty = true;
}
void RenderScene::trim() {
    if (m_movers.empty() || m_head.empty()) return; vector<u32> refs(m_movers.size()); for (auto& in : m_inst) if (in.mover != 0xFFFF) refs[in.mover]++; std::erase_if(m_moverOf, [&](auto& p) { return !refs[p.second]; });
    for (bool again = true; again;) { again = false; for (u32* l = &m_head[0]; *l != ~0u; l = &m_inst[*l].next) if (const u32 i = *l; m_inst[i].copyOf != ~0u && !refs[m_inst[i].copyOf >> 4]) { *l = m_inst[i].next; removeInstance(i); again = true; break; } }
}
void RenderScene::removeEntity(Entity e) { u32 k = e.index(); if (k >= m_head.size()) return; while (m_head[k] != ~0u) { u32 i = m_head[k]; m_head[k] = m_inst[i].next; removeInstance(i); } m_entityModel[k] = nullptr; m_poses.erase(k); if (auto it = m_plants.find(e.id); it != m_plants.end()) { for (auto& v : it->second) for (auto& p : v) if (p.table != ~0u) m_tables.free(p.table, p.tableCount); m_plants.erase(it); m_landscape.refresh(); } }
void RenderScene::addEntity(Entity e) {
    u32 k = e.index(); if (k >= m_head.size()) { m_head.resize(k + 256, ~0u); m_entityModel.resize(k + 256, nullptr); } if (!m_world->valid(e)) return;
    if (m_world->has<Terrain>(e) && m_world->visible(e)) if (auto it = m_landscape.grounds().find(e.id); it != m_landscape.grounds().end()) for (auto& c : it->second.chunks) if (c.model && c.model->state == AssetState::Ready) addModel(e, c.model, {it->second.material}, -1, RAYMASK_ALL);
    if (Foliage* f = m_world->get<Foliage>(e)) addPlants(e, *f); MeshRenderer* r = m_world->get<MeshRenderer>(e); if (!r || r->model.path.empty()) return;
    ModelAsset* a = model(r->model.path); m_entityModel[k] = a; if (a->state != AssetState::Ready || !m_world->visible(e)) return; vector<MaterialAsset*> over; for (auto& p : r->materials) over.push_back(p.path.empty() ? nullptr : material(p.path));
    if (r->model.path.rfind("core:", 0) == 0) for (u32 i = 0; i < a->data.materials.size(); i++) if (auto* n = natureMaterial(r->model.path, a->data.materials[i].name)) { if (over.size() <= i) over.resize(i + 1); if (!over[i]) over[i] = n; }
    addModel(e, a, over, r->part, (r->castShadows ? RAYMASK_SHADOW : 0) | (r->visibleInReflections ? RAYMASK_VISIBLE | RAYMASK_SCATTER : 0));
}
u32 RenderScene::moverFor(ModelAsset* a, const vector<MaterialAsset*>& over, u32 p, bool always) {
    const ModelPart& part = a->data.parts[p]; const ModelMesh& me = a->data.meshes[part.mesh]; if (part.skin >= 0) return 0xFFFF; string key; bool moves = false; for (auto& q : me.geometries) { const MaterialAsset* m = q.material < over.size() && over[q.material] ? over[q.material] : a->materials[min<size_t>(q.material, a->materials.size() - 1)]; if (m->flags & MAT_CUSTOM_VERTEX) { const custom::Shader* h = custom::byId(m->flags >> 16); if (!always && (!h || !h->shared)) return 0xFFFF; moves = true; } key += format("%x:%x,", m->id, m->flags); } if (!moves) return 0xFFFF;
    key += format("%p:%u:%u", static_cast<void*>(a), a->version, p); if (auto it = m_moverOf.find(key); it != m_moverOf.end()) return it->second; if (m_movers.size() >= 0xFFFE) return 0xFFFF; const u32 n = u32(m_movers.size()); Mover& v = m_movers.emplace_back(); v.model = a; v.over = over; v.part = p; m_moverOf[key] = n; return n;
}
void RenderScene::makeCopies() { // the copies somebody asked for, and an end for those nobody has looked at for a while
    for (u32 id : m_copiesAsked) { Copy& c = copyOf(id); c.asked = false; if (c.skin) continue; Mover& v = m_movers[id >> 4]; const u32 k = id & 3; const vector<MaterialAsset*> over = v.over; const u32 i = addModel({}, v.model, over, i32(v.part), 0, true, float3(f32(k) * 37.f + 3, 0, f32(k) * 61.f + f32(v.part) * 5), id >> 2 & 3); if (m_inst[i].skin) copyOf(id).skin = m_inst[i].skin.get(), m_inst[i].copyOf = id, m_inst[i].skin->period = 4; /* a leaf moves a few millimetres in that time */ } m_copiesAsked.clear();
    if (m_head.empty() || rhi::frameIndex() % 64) return; for (u32* l = &m_head[0]; *l != ~0u; l = &m_inst[*l].next) if (const u32 i = *l; m_inst[i].copyOf != ~0u) if (const Copy& c = copyOf(m_inst[i].copyOf); !c.users && rhi::frameIndex() > c.wanted + 1200) { *l = m_inst[i].next; removeInstance(i); return; }
}
u32 RenderScene::addModel(Entity e, ModelAsset* a, const vector<MaterialAsset*>& over, i32 only, u32 rayMask, bool hidden, float3 offset, u32 lod) { // returns the last instance
    const u32 k = e.index(); const bool selected = std::find(m_selected.begin(), m_selected.end(), e) != m_selected.end(); u32 i = ~0u;
    for (u32 p = 0; p < a->data.parts.size(); p++) {
        if (only >= 0 && u32(only) != p) continue; const u32 mover = hidden ? 0xFFFFu : moverFor(a, over, p); const ModelPart& part = a->data.parts[p]; i = u32(m_inst.size()); m_inst.emplace_back(); Inst& in = m_inst.back(); in.entity = e; in.model = a; in.part = p; in.mesh = part.mesh; in.next = m_head[k]; in.hidden = hidden; in.offset = offset; in.mover = u16(mover); m_head[k] = i; m_gpu.resizeDense(i + 1);
        const ModelMesh& me = a->data.meshes[part.mesh]; gpu::Instance g{}; g.materialTable = NO_INDEX; g.entity = e.id; g.flags = hidden ? 0 : INST_VISIBLE | (selected ? INST_SELECTED : 0); g.rayMask = hidden ? 0 : rayMask;
        if (!over.empty()) { // override slots follow the material order of the model
            vector<u32> t(me.submeshes, NO_INDEX); bool any = false; for (auto& q : me.geometries) if (q.material < over.size() && over[q.material]) { t[q.submesh] = over[q.material]->id; any = true; if ((over[q.material]->flags & MAT_NONOPAQUE) && !(a->materials[q.material]->flags & MAT_NONOPAQUE)) g.flags |= INST_FORCE_ALPHA; }
            if (any) { in.tableCount = me.submeshes; in.table = m_tables.alloc(in.tableCount); for (u32 q = 0; q < in.tableCount; q++) m_tables.edit(in.table + q) = t[q]; g.materialTable = in.table; } }
        bool deform = false, clear = true; for (auto& q : me.geometries) clear &= (g_materials[materialOf(in, q)].flags & MAT_CLEAR) != 0; in.see = false; for (auto& q : me.geometries) { const u32 f = g_materials[materialOf(in, q)].flags; in.see |= (f & MAT_TRANSMISSIVE) != 0; m_glass |= (f & (MAT_TRANSMISSIVE | MAT_VEIL)) != 0; m_panes |= (f & MAT_VEIL) != 0; } if (clear) g.rayMask &= ~(RAYMASK_SHADOW | RAYMASK_SCATTER); for (auto& q : me.geometries) deform |= (g_materials[materialOf(in, q)].flags & MAT_CUSTOM_VERTEX) != 0;
        if (const bool bones = part.skin >= 0 && me.skinOffset != ~0u; bones || (deform && mover == 0xFFFFu)) { createSkin(in, !bones, lod); g.flags |= INST_SKINNED; g.mesh = in.skin->mesh; m_skinned.push_back(i); }
        m_gpu.edit(i) = g; if (!hidden) m_meshLightsDirty = m_keptDirty = true; setTransform(i, true); if (!in.skin) selectLod(i, true);
    } return i;
}
u32 RenderScene::materialOf(const Inst& in, const ModelGeometry& g) const { u32 id = in.table != ~0u ? m_tables[in.table + g.submesh] : NO_INDEX; return id != NO_INDEX ? id : in.model->materials[min<size_t>(g.material, in.model->materials.size() - 1)]->id; }
void RenderScene::createSkin(Inst& in, bool deform, u32 lod) {
    const ModelMesh& me = in.model->data.meshes[in.mesh]; lod = min(lod, u32(me.lods.size()) - 1); in.skin = std::make_unique<Skin>(); Skin& s = *in.skin; s.deform = deform; s.period = deform ? 2 : 1; s.vertexCount = deform ? me.lods[lod].vertices : me.vertexCount; s.buffer = rhi::createBuffer({.size = u64(s.vertexCount) * 40, .uav = true, .name = "skinned vertices"}); s.mesh = g_meshes.alloc(2); /* the second one: what shadow maps draw */ gpu::Mesh m = g_meshes[in.model->lods[in.mesh][0].mesh]; m.sphere.w *= 1.5f; g_meshes.edit(s.mesh) = m; skinLod(in, lod);
}
void RenderScene::skinLod(Inst& in, u32 lod) { // all levels share the moved vertices, only the triangles and what the rays see change
    const ModelMesh& me = in.model->data.meshes[in.mesh]; const ModelLod& L = me.lods[lod]; const u32 from = in.model->lods[in.mesh][lod].mesh, coarse = in.skin->deform ? in.model->lods[in.mesh][lod].shadow : ~0u; Skin& s = *in.skin; if (s.geometryCount) g_geometries.free(s.geometry, s.geometryCount); if (s.blas.va) s_pool.release(s.blas); s.blas = {}; s.built = false; s.rebuild = true; in.lod = u8(lod); s.geometryCount = L.geometryCount * (coarse != ~0u ? 2 : 1); s.geometry = g_geometries.alloc(s.geometryCount);
    for (u32 i = 0; i < s.geometryCount; i++) { gpu::Geometry g = g_geometries[i < L.geometryCount ? g_meshes[from].geometryOffset + i : g_meshes[coarse].geometryOffset + i - L.geometryCount]; g.vertexBuffer = s.buffer.srv; g.positionOffset = 0; g.prevPositionOffset = s.vertexCount * 12; g.attribOffset = s.vertexCount * 24; g_geometries.edit(s.geometry + i) = g; }
    const float4 sphere = g_meshes[s.mesh].sphere; gpu::Mesh m = g_meshes[from]; m.geometryOffset = s.geometry; m.rayGeometryOffset = s.geometry + (coarse != ~0u ? L.geometryCount : 0); m.blasLo = m.blasHi = 0; m.sphere = sphere; m.shadowMesh = NO_INDEX;
    if (coarse != ~0u) { gpu::Mesh q = g_meshes[coarse]; q.geometryOffset = q.rayGeometryOffset = s.geometry + L.geometryCount; q.blasLo = q.blasHi = 0; q.sphere = sphere; q.shadowMesh = NO_INDEX; g_meshes.edit(s.mesh + 1) = q; m.shadowMesh = s.mesh + 1; } g_meshes.edit(s.mesh) = m; m_tlasDirty = true;
}
void RenderScene::publishBlas(ModelAsset* a, u32 mesh, u32 lod) { auto& l = a->lods[mesh][lod]; gpu::Mesh& m = g_meshes.edit(l.mesh); m.blasLo = u32(l.blas.va); m.blasHi = u32(l.blas.va >> 32); }
void RenderScene::requestBlas(ModelAsset* a, u32 mesh, u32 lod) { auto& l = a->lods[mesh][lod]; if (l.blasState == ModelLodGpu::None) { l.blasState = ModelLodGpu::Queued; m_queue.push_back({a, a->version, mesh, lod}); } }
void RenderScene::selectLod(u32 i, bool force) {
    Inst& in = m_inst[i]; if (in.skin) { if (!force) return; // far away fewer triangles, and the rays see a pose that is a few frames old
        Skin& s = *in.skin; if (s.deform) return; const auto& lods = in.model->data.meshes[in.mesh].lods; const float3 to = in.center - m_cam.position; const f32 d = length(to), pixels = in.radius / max((d - in.radius) * m_cam.pixelAngle, 1e-6f), limit = max(d - in.radius, .05f) * m_cam.pixelAngle * 1.2f / max(m_gpu[i].maxScale, 1e-6f); u32 want = 0; for (u32 l = 1; l < lods.size(); l++) if (lods[l].error < limit * (l == in.lod ? 1.2f : 1.f)) want = l; else break; if (want != in.lod) { if (want < in.lod) s.fresh = true; /* vertices that were not moved so far */ s.dirty = true; skinLod(in, want); }
        s.period = pixels > 220 ? 1 : pixels > 90 ? 2 : pixels > 40 ? 3 : 5; return; }
    auto& lods = in.model->data.meshes[in.mesh].lods; auto& gl = in.model->lods[in.mesh]; f32 dist = max(distance(in.center, m_cam.position) - in.radius, 0.05f); 
    f32 scale = in.radius / max(in.model->data.meshes[in.mesh].sphere.w, 1e-6f), limit = dist * m_cam.pixelAngle * 0.8f / max(scale, 1e-9f);
    u32 want = 0; for (u32 l = 1; l < lods.size(); l++) if (lods[l].error < limit * (l == in.lod ? 1.15f : 1.f)) want = l; else break; // hysteresis keeps the choice stable
    if (in.mover != 0xFFFF) { // near the camera: one of the copies that move in the wind, in the level that fits. A new one is ready after a frame or two
        const u32 phase = in.entity.index() % Landscape::kPhases, base = in.mover * 16u + phase; u32 slot = 0xFF; if (dist < (in.sharing != 0xFF ? 50.f : 45.f)) { const u32 l = min(want, kCopyLods - 1); if (Copy& c = copyOf(base + l * 4); !c.skin && !c.asked) c.asked = true, m_copiesAsked.push_back(base + l * 4); copyOf(base + l * 4).wanted = rhi::frameIndex();
            auto ready = [&](u32 q) { const Copy& c = copyOf(base + q * 4); return c.skin && (c.skin->built || (!m_rays && !c.skin->fresh)) && !c.skin->asleep; }; if (ready(l)) slot = l * 4 + phase; else if (in.sharing != 0xFF) slot = in.sharing; else for (u32 q = 0; q < kCopyLods; q++) if (ready(q)) slot = q * 4 + phase; }
        if (slot != in.sharing) { if (in.sharing != 0xFF) copyOf(in.mover * 16u + in.sharing).users--; in.sharing = u8(slot); gpu::Instance& g = m_gpu.edit(i); m_tlasDirty = true; if (slot != 0xFF) { Copy& c = copyOf(in.mover * 16u + slot); c.users++; g.mesh = c.skin->mesh; g.flags |= INST_SKINNED; } else { g.flags &= ~INST_SKINNED; force = true; } }
        if (slot != 0xFF) { in.lod = u8(slot >> 2); return; }
    }
    requestBlas(in.model, in.mesh, want);
    u32 use = want; if (m_rays && gl[want].blasState != ModelLodGpu::Built) { i32 best = -1; for (u32 l = 0; l < gl.size(); l++) if (gl[l].blasState == ModelLodGpu::Built && (best < 0 || std::abs(i32(l) - i32(want)) < std::abs(best - i32(want)))) best = i32(l); if (best >= 0) use = u32(best); } // raster and ray tracing switch together
    if (force || use != in.lod) { in.lod = u8(use); m_gpu.edit(i).mesh = gl[use].mesh; m_tlasDirty = true; }
}
// ---- terrain and foliage: chunks are ordinary instances, plants fill a block of the table behind them ----------------
void RenderScene::replaceChunk(ModelAsset* a) {
    for (auto& [id, g] : m_landscape.grounds()) if (const u32 k = g.entity.index(); k < m_head.size() && a->path.compare(4, g.name.size(), g.name) == 0 && m_world->valid(g.entity)) for (auto& c : g.chunks) if (c.model == a) {
        for (u32* l = &m_head[k]; *l != ~0u; l = &m_inst[*l].next) if (m_inst[*l].model == a) { const u32 i = *l; *l = m_inst[i].next; removeInstance(i); break; } if (a->state == AssetState::Ready && m_world->visible(g.entity)) addModel(g.entity, a, {g.material}, -1, RAYMASK_ALL); return; }
}
void RenderScene::addPlants(Entity e, Foliage& f) {
    auto& all = m_plants[e.id]; all.clear(); for (auto& m : f.models) {
        auto& parts = all.emplace_back(); ModelAsset* a = model(m.path); if (a->state != AssetState::Ready) continue; vector<MaterialAsset*> over(a->data.materials.size()); bool moving = false; for (u32 i = 0; i < over.size(); i++) { over[i] = i < f.materials.size() && !f.materials[i].path.empty() ? material(f.materials[i].path) : natureMaterial(m.path, a->data.materials[i].name); }
        for (u32 p = 0; p < a->data.parts.size(); p++) {
            PlantPart q; q.model = a; q.mesh = a->data.parts[p].mesh; q.transform = a->data.parts[p].transform; const ModelMesh& me = a->data.meshes[q.mesh]; vector<u32> t(me.submeshes, NO_INDEX); bool any = false; for (auto& g : me.geometries) { MaterialAsset* o = g.material < over.size() ? over[g.material] : nullptr; if (o) { t[g.submesh] = o->id; any = true; q.force |= (o->flags & MAT_NONOPAQUE) && !(a->materials[g.material]->flags & MAT_NONOPAQUE); moving |= (o->flags & MAT_CUSTOM_VERTEX) != 0; } }
            if (any) { q.tableCount = me.submeshes; q.table = m_tables.alloc(q.tableCount); for (u32 i = 0; i < q.tableCount; i++) m_tables.edit(q.table + i) = t[i]; }
            if (moving) q.mover = u16(moverFor(a, over, p, true)); parts.push_back(q);
        } } m_landscape.refresh();
}
void RenderScene::writeSlot(u32 s) {
    if (m_slotCopy.size() <= s) m_slotCopy.resize(size_t(s) + 4096, ~0u); u32& shows = m_slotCopy[s]; if (shows != ~0u) copyOf(shows).users--, shows = ~0u;
    const Landscape::Slot& q = m_landscape.slots()[s]; gpu::Instance g{}; const Foliage* f = q.model && q.shown ? m_world->get<Foliage>(q.model->entity) : nullptr; auto it = f ? m_plants.find(q.model->entity.id) : m_plants.end();
    if (it != m_plants.end() && q.variant < it->second.size() && q.part < it->second[q.variant].size()) {
        PlantPart& p = it->second[q.variant][q.part]; mat4 m; for (int i = 0; i < 3; i++) m.r[i] = q.world[i]; m.r[3] = {0, 0, 0, 1}; m = m * p.transform; setRows(g.world, m); memcpy(g.prevWorld, g.world, sizeof g.world); g.maxScale = maxScale(m); g.entity = q.model->entity.id; g.materialTable = p.table == ~0u ? NO_INDEX : p.table; g.flags = INST_VISIBLE | (p.force ? INST_FORCE_ALPHA : 0); g.rayMask = !f->shadows ? 0 : p.model->data.meshes[p.mesh].sphere.w * g.maxScale < 1.3f ? RAYMASK_FINE | RAYMASK_VISIBLE : RAYMASK_ALL;
        auto& lods = p.model->data.meshes[p.mesh].lods; const f32 limit = max(q.distance, 1.f) * m_cam.pixelAngle * clamp(p.model->data.meshes[p.mesh].sphere.w * .6f, 1.2f, 3.2f) / max(g.maxScale, 1e-6f); u32 want = 0; /* in the crown of a tree three pixels do not show */ for (u32 l = 1; l < lods.size(); l++) if (lods[l].error < limit) want = l; else break;
        if (p.mover != 0xFFFF && q.distance < min(f->radius * .5f, 45.f)) { // near: a copy that moves in the wind, in the level that fits; the still model until it is there
            const u32 base = p.mover * 16u + q.phase, l = min(want, kCopyLods - 1); if (Copy& c = copyOf(base + l * 4); !c.skin && !c.asked) c.asked = true, m_copiesAsked.push_back(base + l * 4); copyOf(base + l * 4).wanted = rhi::frameIndex(); auto ready = [&](u32 k) { const Copy& c = copyOf(base + k * 4); return c.skin && (c.skin->built || (!m_rays && !c.skin->fresh)) && !c.skin->asleep; }; if (ready(l)) shows = base + l * 4; else { m_slotsWaiting.push_back(s); for (u32 k = 0; k < kCopyLods && shows == ~0u; k++) if (ready(k)) shows = base + k * 4; }
        }
        if (shows != ~0u) { Copy& c = copyOf(shows); c.users++; g.mesh = c.skin->mesh; g.flags |= INST_SKINNED; } else { if (f->shadows) requestBlas(p.model, p.mesh, want); g.mesh = p.model->lods[p.mesh][want].mesh; }
    } m_gpu.edit(m_extBase + s) = g;
}
void RenderScene::updateLandscape() {
    World& w = *m_world; if (w.owners<Terrain>().empty() && m_landscape.grounds().empty()) return; if (m_landscape.updateGround(w, m_cam.position)) { vector<Entity> v(w.owners<Terrain>().begin(), w.owners<Terrain>().end()); for (Entity e : v) { removeEntity(e); addEntity(e); } m_tlasDirty = m_changed = true; }
    m_slotsDirty.clear(); m_landscape.hurry = m_loading; if (m_landscape.updateFoliage(w, m_cam.position, m_slotsDirty)) m_changed = true; if (!m_landscape.used()) return; const u32 need = u32(m_inst.size()) + 64;
    if (!m_extBase || need > m_extBase) { const u32 from = u32(m_inst.size()); m_extBase = u32(alignUp<u64>(need + need / 4, 1024)); m_gpu.resizeDense(m_extBase + m_landscape.used()); for (u32 i = from; i < m_extBase; i++) m_gpu.edit(i) = {}; m_slotsDirty.resize(m_landscape.used()); for (u32 i = 0; i < m_slotsDirty.size(); i++) m_slotsDirty[i] = i; }
    if (rhi::frameIndex() % 4 == 0) { m_slotsDirty.insert(m_slotsDirty.end(), m_slotsWaiting.begin(), m_slotsWaiting.end()); m_slotsWaiting.clear(); } if (m_slotsDirty.empty()) return; m_gpu.resizeDense(m_extBase + m_landscape.used()); std::sort(m_slotsDirty.begin(), m_slotsDirty.end()); m_slotsDirty.erase(std::unique(m_slotsDirty.begin(), m_slotsDirty.end()), m_slotsDirty.end()); for (u32 i : m_slotsDirty) if (i < m_landscape.used()) writeSlot(i); m_tlasDirty = true;
}
bool RenderScene::pose(Entity e, const ModelData*& m, Pose& out) const { if (!m_world || e.index() >= m_entityModel.size() || !m_entityModel[e.index()] || m_entityModel[e.index()]->state != AssetState::Ready) return false; m = &m_entityModel[e.index()]->data; auto it = m_poses.find(e.index()); if (it != m_poses.end() && !it->second.nodes.empty()) out = it->second; else restPose(*m, out); return true; }
// The box around a glowing part of an instance, as it stands in the world. False: it is not one any more, a shear made it crooked
static bool boxOf(gpu::Light& l, const ModelGeometry& g, const float4 (&m)[3]) {
    float3 v[3]; f32 len[3]; for (int k = 0; k < 3; k++) { v[k] = float3(m[0][k], m[1][k], m[2][k]) * g.box[k]; len[k] = length(v[k]); } for (int k = 0; k < 3; k++) if (std::abs(dot(v[k], v[(k + 1) % 3])) > .03f * len[k] * len[(k + 1) % 3]) return false;
    int t = g.front ? std::abs(g.front) - 1 : len[0] <= len[1] && len[0] <= len[2] ? 0 : len[1] <= len[2] ? 1 : 2; float3 a = v[(t + 1) % 3], b = v[(t + 2) % 3]; if (g.front && dot(cross(a, b), float3(m[0][t], m[1][t], m[2][t])) * f32(g.front) < 0) std::swap(a, b);
    l.ax = a.x; l.ay = a.y; l.az = a.z; l.bx = b.x; l.by = b.y; l.bz = b.z; l.thick = g.front ? 0 : len[t]; return lengthSq(a) > 1e-12f && lengthSq(b) > 1e-12f;
}
// Every emissive submesh of an instance becomes one light. The shader picks a triangle of the current LOD, so moving and animated meshes need no update here.
void RenderScene::collectMeshLights() {
    m_meshLightsDirty = false; m_emissiveVersion = g_emissiveVersion; m_meshLights.clear(); m_lightsDirty = true;
    for (u32 i = 0; i < m_inst.size(); i++) {
        const Inst& in = m_inst[i]; const ModelMesh& me = in.model->data.meshes[in.mesh]; const ModelLod& L = me.lods[0]; const gpu::Instance& gi = m_gpu[i]; bool any = false, tiny = true; const size_t first = m_meshLights.size();
        if (gi.flags & INST_VISIBLE) for (u32 k = 0; k < L.geometryCount; k++) {
            const ModelGeometry& g = me.geometries[L.firstGeometry + k]; const u32 id = materialOf(in, g);
            const gpu::Material& m = g_materials[id]; f32 lum = .2126f * m.emissiveR + .7152f * m.emissiveG + .0722f * m.emissiveB; if (lum <= 0 || (m.flags & MAT_UNLIT)) continue;
            f32 r = g.ball.w * gi.maxScale, area = g.area * gi.maxScale * gi.maxScale; gpu::Light l{}; l.type = LIGHT_MESH;
            if (g.box.w > 0 && !in.skin && m.texEmissive == NO_INDEX && boxOf(l, g, gi.world)) { const f32 x = length(float3(l.ax, l.ay, l.az)), y = length(float3(l.bx, l.by, l.bz)), z = l.thick; const bool pane = g.front && !(m.flags & MAT_DOUBLE_SIDED); l.shape = pane ? SHAPE_PANE : SHAPE_BOX; area = g.box.w * (pane ? 4 * x * y : 8 * (x * y + y * z + z * x)); if (!g.front && g.box.w < .65f && z > .75f * max(x, y)) l.shape = SHAPE_BALL, r = (x + y + z) / 3; else r = std::sqrt(x * x + y * y + z * z); }
            else if (!in.skin && m.texEmissive == NO_INDEX && area > .45f * 4 * kPi * r * r && area < 1.4f * 4 * kPi * r * r) l.shape = SHAPE_BALL; // a bulb that is open below
             l.extra = i; memcpy(&l.dx, &k, 4); l.radius = r; l.cr = l.cg = l.cb = max(m.emissiveR, max(m.emissiveG, m.emissiveB)) * min(kPi * r * r, area); /* an upper bound, for lightMatters() */ l.power = max(kPi * lum * area * (m.texEmissive != NO_INDEX ? .3f : 1.f), 1e-9f); { const f32 mean = area * .25f * (m.texEmissive != NO_INDEX ? .3f : 1.f); l.dy = m.emissiveR * mean; l.dz = m.emissiveG * mean; l.cosOuter = m.emissiveB * mean; l.range = std::sqrt(l.power * 1600); tiny &= r < .35f; l.cosInner = 1; } m_meshLights.push_back(l); any = true; // the power only steers the sampling
        }
        if (!tiny) for (size_t k = first; k < m_meshLights.size(); k++) m_meshLights[k].cosInner = 0; // lighting = Fast shades with a tiny one as with a round lamp, and leaves large ones to the rays that hit them
        if (const u32 is = any ? tiny ? INST_LIGHT | INST_BULB : INST_LIGHT : 0; is != (gi.flags & (INST_LIGHT | INST_BULB))) { gpu::Instance& e = m_gpu.edit(i); e.flags = (e.flags & ~(INST_LIGHT | INST_BULB)) | is; }
    }
}
void RenderScene::rebuildLights() {
    m_lights.clear(); m_lampKeys.clear(); m_lampsNew = true; m_lightsDirty = false; m_lightsUpload = true; m_changed = true; m_lightPower = 0;
    m_world->each<Light>([&](Entity e, Light& l) {
        if (!l.enabled || l.intensity <= 0 || !m_world->visible(e)) return; const mat4& w = m_world->matrix(e); float3 p = w.position(), d = normalize(w.column(2) * -1.f); f32 lm = l.intensity / 1000.f; gpu::Light g{}; g.px = p.x; g.py = p.y; g.pz = p.z; g.dx = d.x; g.dy = d.y; g.dz = d.z; g.range = max(l.range, .01f); f32 k;
        if (l.type == 1) { f32 co = std::cos(radians(l.outerAngle)), ci = std::cos(radians(min(l.innerAngle, l.outerAngle - .1f))); g.type = LIGHT_SPOT; g.cosInner = ci; g.cosOuter = co; g.radius = l.radius; k = lm / (2 * kPi * max(1 - (co + ci) * .5f, 1e-4f)); }
        else if (l.type == 2) { float3 t = normalize(w.column(0)); g.type = LIGHT_RECT; g.extra = octPack16(t); g.cosInner = l.size.x * .5f * length(w.column(0)); g.cosOuter = l.size.y * .5f * length(w.column(1)); k = lm / kPi; }
        else { g.type = LIGHT_SPHERE; g.radius = l.radius; k = lm / (4 * kPi); }
        g.cr = l.color.x * k; g.cg = l.color.y * k; g.cb = l.color.z * k; g.power = max((.2126f * l.color.x + .7152f * l.color.y + .0722f * l.color.z) * lm, 1e-9f); m_lightPower += g.power; m_lights.push_back(g); m_lampKeys.push_back(e.index());
    });
    if (m_glow) for (auto& l : m_meshLights) { m_lightPower += l.power; m_lights.push_back(l); m_lampKeys.push_back(l.extra | 1u << 31); }
}
// The light cache averages hundreds of samples, so it has to be told when a lamp goes on or off for good, and where. It cannot see that by itself: where light comes through a small window most samples are dark for a long time as well.
// Things that move right in front of the camera, a weapon or a hand: `air` in passes/gather.hlsl. They stay marked for a second after they have stopped
// share: what all of them fade by. It is applied where the light is read: at the lamps it would need several pictures to get through all the reflections
u32 RenderScene::liveLamps(u32 out[4], float3 eye, f32* share) const { auto fade = [&](u32 i) { if (m_lights[i].thick < 0) return 1.f; for (auto& f : m_fading) if (f.first == i) return f.second; return 0.f; }; f32 best[4] = {}; for (u32 k = 0; k < 4; k++) out[k] = NO_INDEX; for (u32 i = 0; i < m_lights.size(); i++) { const gpu::Light& l = m_lights[i]; if (l.type == LIGHT_MESH || (l.thick >= 0 && (m_fading.empty() || fade(i) <= 0))) continue; f32 v = l.power / (1 + lengthSq(float3(l.px, l.py, l.pz) - eye)); u32 at = i; for (u32 k = 0; k < 4; k++) if (v > best[k]) { std::swap(v, best[k]); std::swap(at, out[k]); if (at == NO_INDEX) break; } } f32 most = 0; for (u32 k = 0; k < 4; k++) if (out[k] != NO_INDEX) most = max(most, fade(out[k])); if (share) *share = most; u32 all = 0; for (u32 k = 0; k < 4; k++) if (out[k] != NO_INDEX && most > 0) all |= u32(fade(out[k]) / most * 255 + .5f) << (k * 8); return all; }
void RenderScene::touch(float3 c, f32 r) { if (r <= 0) return; for (float4& s : m_touched) if (distance(s.xyz(), c) < .5f * min(r, s.w) && r < 2 * s.w && s.w < 2 * r) { s = {c, max(s.w, r)}; return; } if (m_touched.size() >= 1024) { /* one a picture: more than that joins the one next to it. Never the last one: it would grow over the whole level, and all of it would be learned again */ float4* best = nullptr; f32 least = FLT_MAX; for (float4& s : m_touched) if (const f32 w = max(s.w, distance(s.xyz(), c) + r) - s.w; w < least) { least = w; best = &s; } best->w += least; return; } m_touched.push_back({c, r}); }
void RenderScene::markHeld(f32 dt) {
    for (u32 i : m_movedNow) { if (i >= m_inst.size()) continue; Inst& in = m_inst[i]; if (in.live <= 0) { if (in.kept.key && nudged(i)) continue; drop(in.kept); m_gpu.edit(i).flags |= INST_LIVE; m_live.push_back(i); m_tlasDirty = true; } in.live = .2f; }
    m_liveTick++; for (size_t k = 0; k < m_live.size();) { const u32 i = m_live[k]; if (i < m_inst.size() && m_inst[i].live > 0 && m_inst[i].counted != m_liveTick /* when others disappear it moves to their place, and is in here twice */) { Inst& in = m_inst[i]; in.counted = m_liveTick; if (!paused) in.live -= min(dt, .05f) /* a picture that took long is no rest */; if (in.live <= 0 && inHand(in)) in.live = .2f; if (in.live > 0) { k++; continue; } in.live = 0; m_keptDirty = true; m_gpu.edit(i).flags &= ~u32(INST_LIVE); m_tlasDirty = true; } m_live[k] = m_live.back(); m_live.pop_back(); }
    for (u32 i : m_movedNow) { if (i >= m_inst.size()) continue; Inst& in = m_inst[i]; if (in.radius > .9f || distance(in.center, m_cam.position) > 1.3f) continue; if (in.held <= 0) { m_gpu.edit(i).flags |= INST_HELD; m_held.push_back(i); m_tlasDirty = true; } in.held = 1; }
    for (size_t k = 0; k < m_held.size();) { const u32 i = m_held[k]; if (i < m_inst.size() && m_inst[i].held > 0) { Inst& in = m_inst[i]; in.held -= dt; if (distance(in.center, m_cam.position) > 1.7f) in.held = 0; if (in.held > 0) { k++; continue; } in.held = 0; m_gpu.edit(i).flags &= ~u32(INST_HELD); m_tlasDirty = true; } m_held[k] = m_held.back(); m_held.pop_back(); }
}
void RenderScene::count(const Kept& k, i32 n) { if (!m_keeping || !k.key) return; Delta& d = m_delta[k.key]; d.n += n; d.at = k.at; if (!d.n) m_delta.erase(k.key); }
u64 RenderScene::keyOf(u32 i) const { // the same in every run: no numbers that depend on the order of loading
    const Inst& in = m_inst[i]; u64 h = hashCombine(hashString(in.model->path), in.part); i32 at[12]; for (u32 k = 0; k < 12; k++) at[k] = i32(std::lround((&m_gpu[i].world[k / 4].x)[k % 4] * 500)); h = hashCombine(h, hashBytes(at, sizeof at));
    for (auto& q : in.model->data.meshes[in.mesh].geometries) { const gpu::Material& m = g_materials[materialOf(in, q)]; h = hashCombine(h, hashCombine(hashBytes(&m.baseColor, sizeof m.baseColor), hashBytes(&m.emissiveR, 12))); } return h | 1;
}
bool RenderScene::nudged(u32 i) const { // a bottle that settles by a centimetre does not change the light
    const Inst& in = m_inst[i]; const float4 (&a)[3] = m_gpu[i].world; f32 turn = 0; for (u32 k = 0; k < 3; k++) turn += lengthSq(a[k].xyz() - in.keptWorld[k].xyz()); return distance(in.center, in.kept.at.xyz()) < .02f + min(in.radius * .1f, .05f) && turn < .0144f * m_gpu[i].maxScale * m_gpu[i].maxScale;
}
vector<RenderScene::Kept> RenderScene::kept() const { vector<Kept> all; for (auto& in : m_inst) if (in.kept.key) all.push_back(in.kept); for (auto& [id, k] : m_known) if (k.kept.key) all.push_back(k.kept); return all; }
void RenderScene::keepInstead(const vector<Kept>& before) { m_keeping = true; m_delta.clear(); for (auto& k : before) count(k, -1); for (auto& k : kept()) count(k, 1); }
f32 RenderScene::different() const { auto much = [](f32 r) { return min(r, 10.f) * min(r, 10.f); }; f32 n = 0, all = 0; for (auto& [id, d] : m_delta) n += much(d.at.w) * std::abs(d.n); if (!n) return 0; for (auto& k : kept()) all += much(k.at.w); return n / max(all, 1.f); } // by what they reach: ten bottles that lie elsewhere are no other room
bool RenderScene::loose(const Known& k) const { if (k.seen != m_lampTick || k.at >= m_lights.size()) return k.loose; const gpu::Light& l = m_lights[k.at]; return l.type == LIGHT_MESH && l.extra < m_inst.size() && m_inst[l.extra].live > 0; }
void RenderScene::keepUp(f32 dt) {
    if (const u32 n = m_landscape.count(); n > m_trees && m_treesWait < 4) { m_treesCalm = 0; m_treesWait += dt; } else m_treesCalm += max(dt, .004f); m_trees = m_landscape.count(); if (!ready()) return;
    if (m_look != g_materialLook && (m_lookWait += dt) > .4f) { m_look = g_materialLook; m_lookWait = 0; for (u32 i = 0; i < m_inst.size(); i++) if (Inst& in = m_inst[i]; in.kept.key && in.live <= 0 && in.kept.key != keyOf(i) && !(in.center.x != in.kept.at.x && nudged(i))) { drop(in.kept); m_keptDirty = true; } }
    if (m_keptDirty) { m_keptDirty = false; for (u32 i = 0; i < m_inst.size(); i++) if (Inst& in = m_inst[i]; !in.kept.key && !in.skin && !in.hidden && in.live <= 0 && in.radius > .04f && in.model && in.model->path.rfind("mem:terrain/", 0) != 0) { memcpy(in.keptWorld, m_gpu[i].world, sizeof in.keptWorld); in.kept = {keyOf(i), float4(in.center, min(in.radius * 5 + .4f, 10.f))}; count(in.kept, 1); }
        for (auto& [id, k] : m_known) if (!k.live && !k.kept.key && k.power > 0 && !loose(k)) { const i32 at[] = {i32(std::lround(k.p.x * 200)), i32(std::lround(k.p.y * 200)), i32(std::lround(k.p.z * 200)), i32(std::lround(k.d.x * 100)), i32(std::lround(k.d.y * 100)), i32(std::lround(k.d.z * 100)), i32(std::lround(std::log2(k.power) * 8))}; k.kept = {hashBytes(at, sizeof at) | 1, float4(k.p, min(k.reach, 60.f))}; count(k.kept, 1); } }
    if (!m_keeping || m_another || m_delta.empty() || (m_deltaWait += dt) < .1f) return; m_deltaWait = 0; changes += u32(m_delta.size()); for (auto& [id, d] : m_delta) touch(d.at.xyz(), d.at.w); m_delta.clear();
}
// A flash of a few frames (a shot, lightning) must not get into it at all, or it would glow for a second afterwards
AABB RenderScene::houses(World& w) const {
    AABB all; for (u32 i = 0; i < m_inst.size(); i++) { const Inst& in = m_inst[i]; if (!in.model || in.skin || in.hidden || in.moved || in.radius < 2.5f || in.radius > 40 || !w.valid(in.entity) || w.get<Terrain>(in.entity) || w.get<Foliage>(in.entity)) continue;
        const AABB& b = in.model->data.meshes[in.mesh].bounds; const float4 (&m)[3] = m_gpu[i].world; for (u32 k = 0; k < 8; k++) { const float4 p(k & 1 ? b.hi.x : b.lo.x, k & 2 ? b.hi.y : b.lo.y, k & 4 ? b.hi.z : b.lo.z, 1); all.add(float3(dot(m[0], p), dot(m[1], p), dot(m[2], p))); } }
    return all;
}
void RenderScene::watchLights(f32 dt) {
    m_hold = {}; m_moved = {}; m_lampSpeed = 0; m_sinceStale += dt; const f32 step = max(dt, .004f), some = m_bulk + 30 * std::log2(1.f + m_landscape.count()); // the rays see walls that were not there before: rooms were full of sky, and that light would take a minute to fade
    if (std::abs(some - m_knownBulk) > .04f * max(some, m_knownBulk)) { m_calm = 0; if ((m_bulkWait += step) > .1f) { m_bulkWait = 0; m_knownBulk = some; if (m_loading) m_rebuilt = true; else relight(); } } else { m_bulkWait = 0; if (m_queue.empty() && (m_calm += step) > 1) m_loading = false; }
    auto join = [](float4& s, float3 c, f32 r) { if (s.w <= 0) { s = {c, r}; return; } const f32 d = distance(s.xyz(), c); if (d + r <= s.w) return; if (d + s.w <= r) { s = {c, r}; return; } const f32 R = (d + r + s.w) * .5f; s = {lerp(s.xyz(), c, (R - s.w) / max(d, 1e-6f)), R}; };
    auto stir = [&](float3 c, f32 r, f32 v) { join(m_moved, c, r); m_lampSpeed = max(m_lampSpeed, v); };
    for (u32 k = 0; k < min(u32(m_movedNow.size()), 512u); k++) { // a door that opens changes the light of a room as much as a switch does, and rays notice that late when nothing in the picture shows it
        const u32 i = m_movedNow[k]; if (i >= m_inst.size()) continue; const Inst& in = m_inst[i]; const f32 away = distance(in.center, m_cam.position); if (in.skin || in.radius < .4f || (in.radius < .8f && away < 1.3f) /* held in the hand */ || away > 24 + in.radius) continue; const float4 (&a)[3] = m_gpu[i].world, (&b)[3] = m_gpu[i].prevWorld; const float4 s(in.model->data.meshes[in.mesh].sphere.xyz(), 1); const float3 was{dot(b[0], s), dot(b[1], s), dot(b[2], s)};
        f32 turn = 0; for (int r = 0; r < 3; r++) turn += lengthSq(a[r].xyz() - b[r].xyz()); turn = std::sqrt(turn * .5f) / max(m_gpu[i].maxScale, 1e-4f); const f32 v = saturate((distance(was, in.center) + turn * in.radius) / step * 1.25f - .25f) * saturate((in.radius - .4f) * 2) * saturate(2 - away / 12); if (v > 0) stir(in.center, 4 + in.radius * 6, v);
    }
    { // a lamp that stands still again becomes part of the light that is kept: always in the editor, in a game only when more than four are on the move
        u32 live = 0, best[4]; for (auto& [id, k] : m_known) if (k.live && k.seen == m_lampTick) live++; m_fading.clear(); if (live > 4) liveLamps(best, m_cam.position);
        for (auto& [id, k] : m_known) { if (k.seen != m_lampTick || k.at >= m_lights.size()) continue; if (k.live) { k.fade = 0; if ((k.calm += step) > 2 && m_lights[k.at].type != LIGHT_MESH && (settleLamps || (live > 4 && std::find(best, best + 4, k.at) == best + 4))) { k.live = false; k.fade = 2.2f; /* the pieces need four pictures until the first of it shows, then they learn a fifth of the rest in each: together it stays as bright as it was */ m_lights[k.at].thick = 0; m_lightsUpload = m_keptDirty = true; } } else if (k.fade > 0) { k.fade *= std::pow(.82f, learning); if (k.fade < .02f) k.fade = 0; if (k.fade > 0) m_fading.push_back({k.at, min(k.fade, 1.f)}); } }
    }
    if (!m_lampsNew && !m_lampsWait) return; m_keptDirty = true; const bool first = m_loading || m_calm < 1; /* the lamps that a scene comes with. Not simply the first one there is: in a house without lamps that was the flash of every shot, and when it went out all light was learned anew */ m_lampsNew = m_lampsWait = false; m_lampTick++; float4 stale{};
    for (u32 i = 0; i < m_lights.size(); i++) { const gpu::Light& l = m_lights[i]; Known& k = m_known[m_lampKeys[i]]; if (k.live && (distance(k.p, float3{l.px, l.py, l.pz}) > .002f || (l.type != LIGHT_SPHERE && dot(k.d, float3{l.dx, l.dy, l.dz}) < .99999f))) k.calm = 0; if (!first && !k.live && l.type != LIGHT_MESH) { k.calm = 0; const float3 at{l.px, l.py, l.pz}, to{l.dx, l.dy, l.dz}; if (!k.seen) k.live = true; else if (distance(k.p, at) > .01f || (l.type != LIGHT_SPHERE && dot(k.d, to) < .99995f)) { k.live = true; drop(k.kept); } } k.seen = m_lampTick; k.at = i; const float3 at{l.px, l.py, l.pz}, to{l.dx, l.dy, l.dz}; if (k.power > 0 && l.type != LIGHT_MESH) { /* a torch that sweeps through a room: its light on the walls is new in every picture, and so is what they send back. 20 degrees per second are nothing, 60 are all of it */ const f32 turned = l.type == LIGHT_SPHERE ? 0 : degrees(std::acos(clamp(dot(k.d, to), -1.f, 1.f))) / 60, v = saturate(max(turned, distance(k.p, at) / 6) / step * 1.5f - .5f); if (v > 0) stir(at, k.reach, v); } k.p = at; k.d = to; k.reach = max(k.reach, min(std::sqrt(l.power * 1000 / (4 * kPi * (!first && l.type == LIGHT_MESH && l.radius < .8f ? dimLux /* a coin that glows in the sun: hundreds of them come and go, and nothing around them gets brighter */ : .5f))), l.type == LIGHT_MESH ? 1e9f : l.range)); if (first) k.power = l.power; }
    for (auto it = m_known.begin(); it != m_known.end();) { Known& k = it->second; const f32 now = k.seen == m_lampTick ? m_lights[k.at].power : 0; if ((k.loose = loose(k))) { drop(k.kept); k.power = now; k.wait = 0; } k.heat = max(k.heat - dt * .5f, 0.f);
        if (max(now, k.power) > 1.3f * min(now, k.power)) { if ((k.wait += max(dt, .002f)) > .08f) { k.wait = 0; if (!k.live && !first) { drop(k.kept); k.live = k.seen != m_lampTick || m_lights[k.at].type != LIGHT_MESH; m_keptDirty = true; } k.power = now; k.calm = 0; if (k.heat < 3) { k.heat += 1; join(stale, k.p, k.reach); } /* one that flickers all the time is left to the average */ } else { join(m_hold, k.p, k.reach); m_lampsWait = true; } } else k.wait = 0;
        if (k.seen == m_lampTick && m_lights[k.at].type != LIGHT_MESH) { gpu::Light& l = m_lights[k.at]; const f32 flash = k.wait > 0 && now > 8 * k.power /* out of the dark: a fire that flickers keeps its bounced light */ ? -1.f : k.live ? -2.f : 0.f; if (l.thick != flash) { l.thick = flash; m_lightsUpload = true; } } // `isFlash` in include/light.hlsl
        if (now <= 0 && k.power <= 0) { drop(k.kept); it = m_known.erase(it); } else ++it; }
    if (stale.w > 0) { if (m_sinceStale < 1 && m_stale.w > 0) join(stale, m_stale.xyz(), m_stale.w); m_sinceStale = 0; m_stale = stale; m_epoch = m_epoch % 255 + 1; }
}

// ---- per frame CPU update -------------------------------------------------------------------------------------------
void RenderScene::update(const SceneCamera& cam, f32 dt, bool animate) {
    m_cam = cam; m_changed = false; World& w = *m_world; for (u32 i : m_movedLast) if (i < m_inst.size()) { Inst& in = m_inst[i]; gpu::Instance& g = m_gpu.edit(i); memcpy(g.prevWorld, g.world, sizeof g.world); in.moved = false; m_changed = true; } m_movedLast.clear();
    if (m_flagsVersion != g_materialFlagsVersion) { m_flagsVersion = g_materialFlagsVersion; m_resync = true; }
    if (m_worldGeneration != w.generation()) { m_worldGeneration = w.generation(); m_resync = m_loading = m_another = true; m_calm = 0; for (auto& [id, k] : m_known) drop(k.kept); m_known.clear(); m_treesCalm = m_treesWait = 0; } /* another scene: nothing of the old one stays */
    if (m_resync) { m_resync = false; for (u32 k = 0; k < m_head.size(); k++) while (m_head[k] != ~0u) { u32 i = m_head[k]; m_head[k] = m_inst[i].next; removeInstance(i); } m_poses.clear(); std::fill(m_entityModel.begin(), m_entityModel.end(), nullptr); w.takeDirty(); w.updateTransforms(); w.takeMoved(); takeChangedModels(); m_plants.clear(); m_movers.clear(); m_moverOf.clear(); m_copiesAsked.clear(); m_slotCopy.clear(); m_slotsWaiting.clear(); vector<Entity> all; for (Entity e : w.entities()) if (w.has<MeshRenderer>(e) || w.has<Terrain>(e) || w.has<Foliage>(e)) all.push_back(e); for (Entity e : all) addEntity(e); m_landscape.refresh(); m_lightsDirty = m_tlasDirty = true; }
    w.updateTransforms();
    const bool lightsExist = !w.owners<Light>().empty() || !m_lights.empty();
    for (Entity e : w.takeDirty()) { const u32 k = e.index(); ModelAsset* was = k < m_entityModel.size() ? m_entityModel[k] : nullptr; auto pose = m_poses.extract(k); f32 live = was || !animate || m_loading ? 0 : .2f; /* what a game makes while it runs is usually on its way: a shot, a monster. What stays where it is belongs to the scene a moment later */ if (was && k < m_head.size()) for (u32 i = m_head[k]; i != ~0u; i = m_inst[i].next) live = max(live, m_inst[i].live); removeEntity(e); addEntity(e); if (live > 0 && k < m_head.size()) for (u32 i = m_head[k]; i != ~0u; i = m_inst[i].next) if (m_inst[i].live <= 0) { m_inst[i].live = live; m_gpu.edit(i).flags |= INST_LIVE; m_tlasDirty = true; m_live.push_back(i); } if (pose && was && k < m_entityModel.size() && m_entityModel[k] == was) m_poses.insert(std::move(pose)); /* an edited component does not interrupt the movement */ if (lightsExist) m_lightsDirty = true; }
    if (auto changed = takeChangedModels(); !changed.empty()) { hash_map<ModelAsset*, bool> set; for (auto* a : changed) set[a] = true; if (!m_movers.empty()) for (u32 i = m_head[0]; i != ~0u; i = m_inst[i].next) if (set.count(m_inst[i].model)) m_resync = true; for (Entity e : w.owners<MeshRenderer>()) if (e.index() < m_entityModel.size() && m_entityModel[e.index()] && set.count(m_entityModel[e.index()])) { removeEntity(e); addEntity(e); } for (auto* a : changed) { if (a->path.rfind("mem:terrain/", 0) == 0) replaceChunk(a); } for (Entity e : w.owners<Foliage>()) for (auto& m : w.get<Foliage>(e)->models) if (set.count(model(m.path))) { removeEntity(e); addEntity(e); break; } std::erase_if(m_queue, [&](Pending& p) { return p.version != p.model->version; }); }
    for (Entity e : w.takeMoved()) { if (e.index() < m_head.size()) for (u32 i = m_head[e.index()]; i != ~0u; i = m_inst[i].next) setTransform(i, false); if (lightsExist && w.has<Light>(e)) m_lightsDirty = true; }
    updateLandscape();
    // Animation: poses are sampled in parallel, then written to parts and bones
    struct Job { Entity e; Animator* a; ModelAsset* m; Pose* p; bool ik, doll; Skeleton* code; }; vector<Job> work; w.each<MeshRenderer>([&](Entity e, MeshRenderer&) {
        if (e.index() >= m_head.size() || m_head[e.index()] == ~0u) return; ModelAsset* m = m_entityModel[e.index()]; if (!m || m->data.nodes.empty()) return; Animator* a = w.get<Animator>(e); Ragdoll* r = w.get<Ragdoll>(e); bool ik = false; for (Entity c : w.children(e)) if (auto* k = w.get<IkTarget>(c); k && k->weight > 0) ik = true; Skeleton* code = w.get<Skeleton>(e); if (code && (!code->active || code->bones.empty())) code = nullptr; if (a || ik || r || code) work.push_back({e, a, m, nullptr, ik, r && r->active, code}); });
    for (auto& j : work) j.p = &m_poses[j.e.index()]; for (auto& j : work) if (j.ik) w.matrix(j.e);
    jobs::parallelFor(u32(work.size()), 4, [&](u32 i) { Job& j = work[i]; if (j.doll && physics().ragdollPose(j.e, w.matrix(j.e), j.m->data, *j.p)) { j.p->limp = true; j.p->world = w.matrix(j.e); return; } if (j.p->limp) { j.p->limp = false; const mat4 k = inverse(w.matrix(j.e)) * j.p->world; j.p->from = j.p->nodes; for (auto& n : j.p->from) n = k * n; const Ragdoll* r = w.get<Ragdoll>(j.e); j.p->left = j.p->total = r ? r->getUp : 0; } if (j.a) evaluatePose(j.m->data, *j.a, *j.p); else restPose(j.m->data, *j.p); if (j.p->left > 0) getUp(j.m->data, *j.p, dt); if (j.ik) solveIk(j.m->data, w, j.e, *j.p, dt); if (j.code) placeBones(j.m->data, *j.code, *j.p); });
    for (auto& j : work) { bool run = (animate && j.a && j.a->playing) || j.ik || j.code || j.doll || j.p->left > 0; if (!run && j.p->frame) continue; j.p->frame = rhi::frameIndex() + 1; for (u32 i = m_head[j.e.index()]; i != ~0u; i = m_inst[i].next) { if (m_inst[i].skin) m_inst[i].skin->dirty = true; else if (j.m->data.parts[m_inst[i].part].node >= 0) setTransform(i, false); } }
    if (!w.owners<Bone>().empty()) { // things held by a bone, with the pose of this very frame
        w.each<Bone>([&](Entity e, Bone& b) { mat4 m; Entity p = w.parent(e); if (!p || b.name.empty() || !nodeMatrix(p, b.name, m)) return; Transform t = w.local(e); float3 s; const mat4 l = inverse(w.matrix(p)) * m; decomposeTRS(l, t.position, t.rotation, s); t.position += rotate(t.rotation, b.position); t.rotation = t.rotation * fromEuler(b.rotation); const Transform& o = w.local(e); if (lengthSq(o.position - t.position) > 1e-12f || std::fabs(o.rotation.x - t.rotation.x) + std::fabs(o.rotation.y - t.rotation.y) + std::fabs(o.rotation.z - t.rotation.z) > 1e-5f) w.setLocal(e, t); });
        w.updateTransforms(); for (Entity e : w.takeMoved()) { if (e.index() < m_head.size()) for (u32 i = m_head[e.index()]; i != ~0u; i = m_inst[i].next) setTransform(i, false); if (lightsExist && w.has<Light>(e)) m_lightsDirty = true; }
    }
    makeCopies(); m_bones.clear(); for (u32 i : m_skinned) {
        Inst& in = m_inst[i]; Skin& s = *in.skin; if (in.copyOf != ~0u && !copyOf(in.copyOf).users && rhi::frameIndex() > copyOf(in.copyOf).wanted + 8) { s.asleep = true; s.dirty = false; continue; } if (s.asleep) s.asleep = false, s.fresh = true;
        if (!in.hidden && !s.fresh && !cam.sees(in.center, in.radius) && (rhi::frameIndex() + i) % (distance(in.center, cam.position) > in.radius + 12 ? 4 : 2)) continue; // out of the picture: only for shadows and reflections
        selectLod(i, true); if (s.deform) { if (cam.time != m_deformTime || s.fresh) s.dirty = m_changed = m_tlasDirty = true; continue; } if (s.dirty) s.settle = true; else if (s.settle) { s.settle = false; s.dirty = true; } if (!s.dirty && !s.fresh) continue; const ModelData& d = in.model->data; const ModelSkin& sk = d.skins[d.parts[in.part].skin]; Pose rest; const Pose* p; if (auto it = m_poses.find(in.entity.index()); it != m_poses.end()) p = &it->second; else { restPose(d, rest); p = &rest; }
        s.boneOffset = u32(m_bones.size()); AABB joints; for (size_t b = 0; b < sk.joints.size(); b++) { const mat4& n = p->nodes[sk.joints[b]]; mat4 k = b < sk.inverseBind.size() ? n * sk.inverseBind[b] : n; m_bones.push_back(k.r[0]); m_bones.push_back(k.r[1]); m_bones.push_back(k.r[2]); joints.add(n.position()); }
        if (joints.valid()) { f32 rest0 = d.meshes[in.mesh].sphere.w * (sk.inverseBind.empty() ? 1.f : maxScale(p->nodes[sk.joints[0]] * sk.inverseBind[0])); gpu::Mesh& m = g_meshes.edit(s.mesh); m.sphere = {joints.center(), length(joints.extent()) + rest0 * .4f}; float3 c = transformPoint(w.matrix(in.entity), joints.center()); in.center = c; in.radius = m.sphere.w * m_gpu[i].maxScale; } m_changed = m_tlasDirty = true;
    }
    m_deformTime = cam.time;
    // LODs: a quarter of the instances per frame is plenty
    u32 n = u32(m_inst.size()); if (n) { u32 count = n < 2000 ? n : n / 4 + 1; for (u32 k = 0; k < count; k++) { if (m_lodCursor >= n) m_lodCursor = 0; selectLod(m_lodCursor++, false); } }
    if (g_emissiveVersion && (m_meshLightsDirty || m_emissiveVersion != g_emissiveVersion)) collectMeshLights();
    if (m_glow) for (auto& l : m_meshLights) { // the shaders ask very often where a light is
        if (l.extra >= m_inst.size()) continue; const Inst& in = m_inst[l.extra]; const ModelMesh& me = in.model->data.meshes[in.mesh]; u32 k; memcpy(&k, &l.dx, 4); k += me.lods[0].firstGeometry; if (k >= me.geometries.size()) continue; const float4 (&m)[3] = m_gpu[l.extra].world; const float4 b(me.geometries[k].ball.xyz(), 1);
        const float3 c = in.skin ? in.center : float3{dot(m[0], b), dot(m[1], b), dot(m[2], b)}; if (c.x != l.px || c.y != l.py || c.z != l.pz) l.px = c.x, l.py = c.y, l.pz = c.z, m_lightsDirty = true; if (l.shape >= SHAPE_BOX) { const gpu::Light was = l; if (!boxOf(l, me.geometries[k], m)) l.shape = 0, m_lightsDirty = true; else if (memcmp(&was.ax, &l.ax, 32)) m_lightsDirty = true; }
    }
    if (m_lightsDirty) rebuildLights(); markHeld(dt); watchLights(dt); keepUp(dt); m_movedLast.swap(m_movedNow); m_movedNow.clear();
    m_stats.instances = n + m_landscape.count(); m_stats.lights = u32(m_lights.size()); m_stats.skinned = u32(m_skinned.size()); m_stats.blasQueued = u32(m_queue.size()); m_stats.blasBytes = s_pool.used; m_stats.triangles = 0; m_bulk = 0; for (auto& in : m_inst) { m_stats.triangles += in.model->data.meshes[in.mesh].lods[in.lod == 0xFF ? 0 : in.lod].triangles; if (!in.skin && in.lod != 0xFF && (!m_rays || in.model->lods[in.mesh][in.lod].blasState == ModelLodGpu::Built)) { const f32 r = min(in.radius, 100.f); m_bulk += r * r; } }
}
bool RenderScene::accelReady() const { return !m_rays || m_queue.empty(); } u32 RenderScene::accelLeft() const { return m_rays ? u32(m_queue.size()) : 0; }
void RenderScene::setRays(bool on) { if (on == m_rays) return; m_rays = on; m_tlasDirty = true; for (u32 i : m_skinned) m_inst[i].skin->rebuild = true; }

// Everything of a plant whose vertices have to move: what is drawn, and the coarser leaves that only rays and shadow maps see
template <class F> static void eachMoving(const ModelMesh& me, u32 lod, F&& f) {
    const ModelLod& L = me.lods[lod]; for (u32 k = 0; k < L.geometryCount; k++) f(me.geometries[L.firstGeometry + k], lod); if (me.rays.empty() || me.rayLod(lod) == lod) return;
    for (u32 k = 0; k < L.geometryCount; k++) if (const ModelGeometry& g = me.geometries[me.rays[lod].firstGeometry + k]; g.loose) f(g, me.rayLod(lod));
}
// ---- GPU work -------------------------------------------------------------------------------------------------------
rhi::Buffer& RenderScene::scratch(Cmd& c, u64 size, u64& offset) {
    size = alignUp<u64>(size, 256); if (!m_scratch || m_scratch.size < size) { rhi::destroy(m_scratch); m_scratch = rhi::createBuffer({.size = max<u64>(size, 16ull << 20), .uav = true, .noViews = true, .name = "BLAS scratch"}); m_scratchUsed = 0; c.transition(m_scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.flush(); }
    if (m_scratchUsed + size > m_scratch.size) { barrierAS(c); m_scratchUsed = 0; } offset = m_scratchUsed; m_scratchUsed += size; return m_scratch;
}
void RenderScene::compact(Cmd& c) {
    auto& list = m_compact[rhi::frameSlot()]; if (list.empty()) return; const u64* sizes = reinterpret_cast<const u64*>(m_infoRead[rhi::frameSlot()].mapped); bool any = false;
    for (auto& k : list) { if (k.version != k.model->version) continue; auto& l = k.model->lods[k.mesh][k.lod]; u64 n = sizes[k.slot]; if (!n || n >= l.blas.size) continue; AccelBlock b = s_pool.alloc(n); c.list->CopyRaytracingAccelerationStructure(b.va, l.blas.va, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT); s_pool.release(l.blas); l.blas = b; publishBlas(k.model, k.mesh, k.lod); any = true; }
    list.clear(); if (any) { barrierAS(c); m_tlasDirty = true; }
}
void RenderScene::buildBlas(Cmd& c) {
    if (m_queue.empty()) return; rhi::GpuScope t(c, "BLAS build"); auto& list = m_compact[rhi::frameSlot()]; u64 budget = 0; size_t done = 0; c.transition(m_info, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.flush(); vector<D3D12_RAYTRACING_GEOMETRY_DESC> geo;
    for (; done < m_queue.size() && budget < 1500000 && list.size() < 1024; done++) {
        Pending p = m_queue[done]; if (p.version != p.model->version) continue; const ModelMesh& me = p.model->data.meshes[p.mesh]; const ModelLod& L = me.ray(p.lod); auto& l = p.model->lods[p.mesh][p.lod]; geo.clear();
        for (u32 i = 0; i < L.geometryCount; i++) { const ModelGeometry& g = me.geometries[L.firstGeometry + i]; geo.push_back(geometryDesc(p.model->buffer.va, p.model->buffer.va, g, g.positionOffset, !(p.model->materials[min<size_t>(g.material, p.model->materials.size() - 1)]->flags & MAT_NONOPAQUE))); }
        AS_BUILD(d); d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL; d.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION; d.Inputs.NumDescs = u32(geo.size()); d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; d.Inputs.pGeometryDescs = geo.data();
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info; rhi::device()->GetRaytracingAccelerationStructurePrebuildInfo(&d.Inputs, &info); l.blas = s_pool.alloc(info.ResultDataMaxSizeInBytes); u64 so; rhi::Buffer& s = scratch(c, info.ScratchDataSizeInBytes, so); d.ScratchAccelerationStructureData = s.va + so; d.DestAccelerationStructureData = l.blas.va;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC pb{m_info.va + list.size() * 8, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE}; c.list->BuildRaytracingAccelerationStructure(&d, 1, &pb);
        l.blasState = ModelLodGpu::Built; publishBlas(p.model, p.mesh, p.lod); list.push_back({p.model, p.version, p.mesh, p.lod, u32(list.size())}); budget += L.triangles + 1000; m_stats.blasBuilt++;
    }
    m_queue.erase(m_queue.begin(), m_queue.begin() + done); barrierAS(c); m_tlasDirty = true; if (!list.empty()) { c.transition(m_info, D3D12_RESOURCE_STATE_COPY_SOURCE); c.flush(); c.list->CopyBufferRegion(m_infoRead[rhi::frameSlot()].res.Get(), 0, m_info.res.Get(), 0, list.size() * 8); }
}
void RenderScene::upload(Cmd& c) {
    s_pool.collect(); m_scratchUsed = 0; if (m_scratch) { c.transition(m_scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.flush(); } compact(c); if (m_rays) buildBlas(c); syncTables(c); m_gpu.sync(c, total()); m_tables.sync(c);
    if (m_lightsUpload || !m_lightBuf) {
        m_lightsUpload = false; u32 n = u32(m_lights.size()); if (!m_lightBuf || m_lightBuf.size < n * sizeof(gpu::Light)) { rhi::destroy(m_lightBuf); rhi::destroy(m_aliasBuf); u32 cap = max(64u, n * 2); m_lightBuf = rhi::createBuffer({.size = cap * sizeof(gpu::Light), .stride = sizeof(gpu::Light), .name = "lights"}); m_aliasBuf = rhi::createBuffer({.size = cap * 16, .stride = 16, .name = "light alias table"}); }
        struct Alias { f32 probability; u32 alias; f32 pdf, pad; }; vector<Alias> a(n); vector<f32> q(n); vector<u32> under, over; for (u32 i = 0; i < n; i++) { a[i].pdf = m_lights[i].power / m_lightPower; q[i] = a[i].pdf * n; (q[i] < 1 ? under : over).push_back(i); }
        while (!under.empty() && !over.empty()) { u32 s = under.back(), l = over.back(); under.pop_back(); a[s].probability = q[s]; a[s].alias = l; q[l] -= 1 - q[s]; if (q[l] < 1) { over.pop_back(); under.push_back(l); } } for (u32 i : under) a[i].probability = 1, a[i].alias = i; for (u32 i : over) a[i].probability = 1, a[i].alias = i;
        c.upload(m_lightBuf, 0, m_lights.data(), n * sizeof(gpu::Light)); c.upload(m_aliasBuf, 0, a.data(), n * 16);
    }
    c.transition(m_lightBuf, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); c.transition(m_aliasBuf, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    if (!m_bones.empty()) { if (!m_boneBuf || m_boneBuf.size < m_bones.size() * 16) { rhi::destroy(m_boneBuf); m_boneBuf = rhi::createBuffer({.size = m_bones.size() * 32, .stride = 16, .name = "bones"}); } c.upload(m_boneBuf, 0, m_bones.data(), m_bones.size() * 16); c.transition(m_boneBuf, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); }
    u32 cap = max(total(), 1u); if (!m_tlasDesc || m_tlasDesc.size < u64(cap) * 64) {
        rhi::destroy(m_tlasDesc); rhi::destroy(m_tlas); cap = max(1024u, cap * 3 / 2); m_tlasDesc = rhi::createBuffer({.size = u64(cap) * 64, .uav = true, .name = "TLAS instances"}); D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in{}; in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL; in.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE; in.NumDescs = cap; in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info; rhi::device()->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info); m_tlas = rhi::createBuffer({.size = info.ResultDataMaxSizeInBytes, .accel = true, .name = "TLAS"}); m_tlasDirty = true; }
}
void RenderScene::buildDynamic(Cmd& c) {
    static rhi::Pipeline *copyP = rhi::computePipeline("passes/deform.hlsl", "copy"), *deformP = rhi::computePipeline("passes/deform.hlsl"), *skinP = rhi::computePipeline("passes/skin.hlsl"), *tlasP = rhi::computePipeline("passes/tlas.hlsl"); vector<u32> work; for (u32 i : m_skinned) if (m_inst[i].skin->dirty || m_inst[i].skin->fresh || m_inst[i].skin->updates) work.push_back(i);
    if (!work.empty()) {
        rhi::GpuScope t(c, "Skinning"); vector<u32> move; for (u32 i : work) { Skin& s = *m_inst[i].skin; if (!s.dirty && !s.fresh) continue; s.dirty = false; s.stale = true; move.push_back(i); c.transition(s.buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); } c.flush(); // all barriers at once, then the GPU works on many bodies side by side
        struct Deform { u32 source, pos, attr, target, count, copyPrevious, indexOffset, indexCount, material, instance, first, simple; }; bool deforms = false; for (u32 i : move) { Skin& s = *m_inst[i].skin; const ModelMesh& me = m_inst[i].model->data.meshes[m_inst[i].mesh];
            if (s.deform) { Deform p{m_inst[i].model->buffer.srv, me.positionOffset, me.attribOffset, s.buffer.uav, s.vertexCount, !s.fresh}; p.instance = i; p.first = me.lods[me.rayLod(m_inst[i].lod)].firstVertex; bool own = true; eachMoving(me, m_inst[i].lod, [&](const ModelGeometry& g, u32) { own &= g.ownVertices || !(g_materials[materialOf(m_inst[i], g)].flags & MAT_CUSTOM_VERTEX); }); s.copied = !own; /* what does not move is copied once */ if (!own || s.fresh) c.compute(copyP, p, (s.vertexCount - p.first + 63) / 64, 1); deforms = true; continue; }
            struct { u32 source, pos, attr, skin, target, count, bones, offset, copyPrevious; } p{m_inst[i].model->buffer.srv, me.positionOffset, me.attribOffset, me.skinOffset, s.buffer.uav, s.vertexCount, m_boneBuf.srv, s.boneOffset, !s.fresh}; c.compute(skinP, p, (me.lods[m_inst[i].lod].vertices + 63) / 64, 1); }
        if (deforms) { for (u32 i : move) if (m_inst[i].skin->deform) c.uav(m_inst[i].skin->buffer.res.Get()); for (u32 i : move) if (Skin& s = *m_inst[i].skin; s.deform) { const ModelMesh& me = m_inst[i].model->data.meshes[m_inst[i].mesh]; Deform p{m_inst[i].model->buffer.srv, me.positionOffset, me.attribOffset, s.buffer.uav, s.vertexCount, !s.fresh}; p.instance = i; eachMoving(me, m_inst[i].lod, [&](const ModelGeometry& g, u32 l) { p.material = materialOf(m_inst[i], g); if (!(g_materials[p.material].flags & MAT_CUSTOM_VERTEX)) return; p.simple = m_inst[i].copyOf != ~0u; /* plants sway too little for new normals */ (void)l; p.indexOffset = g.ownVertices && !s.copied ? NO_INDEX : g.indexOffset; p.first = g.firstVertex; p.indexCount = g.ownVertices && !s.copied ? g.ownVertices : g.indexCount; c.compute(deformP, p, min((p.indexCount + 63) / 64, 65535u), 1); }); } }
        for (u32 i : work) c.transition(m_inst[i].skin->buffer, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); c.flush(); vector<D3D12_RAYTRACING_GEOMETRY_DESC> geo; if (!m_rays) for (u32 i : work) { Skin& s = *m_inst[i].skin; s.fresh = false; s.updates++; } else { rhi::GpuScope t2(c, "Refit");
        for (u32 i : work) {
            Skin& s = *m_inst[i].skin; if (!s.fresh && !s.rebuild && !(s.stale && (rhi::frameIndex() + i) % s.period == 0)) continue; const ModelMesh& me = m_inst[i].model->data.meshes[m_inst[i].mesh]; const u32 shown = m_inst[i].lod == 0xFF ? 0 : m_inst[i].lod; const ModelLod& L = s.deform ? me.ray(shown) : me.lods[shown]; geo.clear(); for (u32 k = 0; k < L.geometryCount; k++) { ModelGeometry g = me.geometries[L.firstGeometry + k]; g.vertexCount = s.vertexCount; geo.push_back(geometryDesc(s.buffer.va, m_inst[i].model->buffer.va, g, 0, !(m_inst[i].model->materials[min<size_t>(g.material, m_inst[i].model->materials.size() - 1)]->flags & MAT_NONOPAQUE))); }
            AS_BUILD(d); d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL; const bool swaying = m_inst[i].copyOf != ~0u; d.Inputs.Flags = (swaying ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD) | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE; d.Inputs.NumDescs = u32(geo.size()); d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; d.Inputs.pGeometryDescs = geo.data();
            if (!s.blas.va) { D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info; rhi::device()->GetRaytracingAccelerationStructurePrebuildInfo(&d.Inputs, &info); s.blas = s_pool.alloc(info.ResultDataMaxSizeInBytes); s.scratch = info.ScratchDataSizeInBytes; s.scratchUpdate = info.UpdateScratchDataSizeInBytes; }
            bool update = s.built && (swaying || (s.updates + i) % 64 != 0); if (update) { d.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE; d.SourceAccelerationStructureData = s.blas.va; } // refit, with a full rebuild every 64 frames
            u64 so; rhi::Buffer& sc = scratch(c, update ? s.scratchUpdate : s.scratch, so); d.ScratchAccelerationStructureData = sc.va + so; d.DestAccelerationStructureData = s.blas.va; c.list->BuildRaytracingAccelerationStructure(&d, 0, nullptr); s.built = true; s.updates++; s.stale = s.fresh = s.rebuild = false;
        } barrierAS(c); }
        // The mesh record learns its BLAS address once; the table upload happens before this point, so patch the GPU copy next frame
        for (u32 i : work) { Skin& s = *m_inst[i].skin; if (g_meshes[s.mesh].blasLo != u32(s.blas.va) || g_meshes[s.mesh].blasHi != u32(s.blas.va >> 32)) { gpu::Mesh& m = g_meshes.edit(s.mesh); m.blasLo = u32(s.blas.va); m.blasHi = u32(s.blas.va >> 32); m_tlasDirty = true; } }
        if (g_meshes.dirty()) g_meshes.sync(c);
    }
    if (!m_tlasDirty || !m_rays) return; m_tlasDirty = false; rhi::GpuScope t(c, "TLAS build"); u32 n = total(); if (n) { struct { u32 out; } push{m_tlasDesc.uav}; c.transition(m_tlasDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); c.compute(tlasP, push, (n + 63) / 64, 1); }
    c.transition(m_tlasDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); c.flush(); AS_BUILD(d); d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL; d.Inputs.Flags = n < 30000 ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD; d.Inputs.NumDescs = n; d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; d.Inputs.InstanceDescs = m_tlasDesc.va;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info; rhi::device()->GetRaytracingAccelerationStructurePrebuildInfo(&d.Inputs, &info); u64 so; rhi::Buffer& sc = scratch(c, info.ScratchDataSizeInBytes, so); d.ScratchAccelerationStructureData = sc.va + so; d.DestAccelerationStructureData = m_tlas.va; c.list->BuildRaytracingAccelerationStructure(&d, 0, nullptr); barrierAS(c);
}
void RenderScene::fill(gpu::FrameConstants& f) const { f.lightHold = m_hold; f.lightStale = m_stale; f.lightEpoch = m_epoch; f.lightMoved = m_moved; f.lightSpeed = m_lampSpeed; f.relit = m_sinceStale < .1f; f.instanceCount = total(); f.lightCount = u32(m_lights.size()); f.meshLightCount = m_glow ? u32(m_meshLights.size()) : 0; if (m_glow) for (auto& l : m_meshLights) f.shapedLights += !l.shape; f.instances = m_gpu.srv(); f.meshes = g_meshes.srv(); f.geometries = g_geometries.srv(); f.materials = g_materials.srv(); f.materialParams = g_params.empty() ? NO_INDEX : g_params.srv(); f.materialTable = m_tables.srv(); f.lights = m_lightBuf.srv; f.lightCdf = m_aliasBuf.srv; f.tlas = m_tlas.srv; }

void RenderScene::select(span<const Entity> sel) {
    auto flag = [&](bool on) { for (Entity e : m_selected) if (e.index() < m_head.size()) for (u32 i = m_head[e.index()]; i != ~0u; i = m_inst[i].next) { gpu::Instance& g = m_gpu.edit(i); g.flags = on ? g.flags | INST_SELECTED : g.flags & ~INST_SELECTED; } }; const vector<Entity> before = m_selected; flag(false); m_selected.clear();
    std::function<void(Entity)> add = [&](Entity e) { if (std::find(m_selected.begin(), m_selected.end(), e) != m_selected.end()) return; m_selected.push_back(e); if (m_world) for (Entity c : m_world->children(e)) add(c); }; for (Entity e : sel) add(e); flag(true); if (m_selected != before) m_tlasDirty = true;
}
AABB RenderScene::bounds(Entity e) {
    AABB b; std::function<void(Entity)> add = [&](Entity x) { if (x.index() < m_head.size()) for (u32 i = m_head[x.index()]; i != ~0u; i = m_inst[i].next) { Inst& in = m_inst[i]; mat4 t; if (in.skin) { AABB s; s.add(in.center - float3(in.radius * .7f)); s.add(in.center + float3(in.radius * .7f)); b.add(s); } else b.add(transformAABB(partMatrix(in, t), in.model->data.meshes[in.mesh].bounds)); } for (Entity c : m_world->children(x)) add(c); }; if (m_world) add(e); return b;
}
bool RenderScene::nodeMatrix(Entity e, string_view node, mat4& out) {
    if (!m_world || e.index() >= m_entityModel.size()) return false; ModelAsset* a = m_entityModel[e.index()]; if (!a || a->state != AssetState::Ready) return false; for (size_t i = 0; i < a->data.nodes.size(); i++) if (a->data.nodes[i].name == node) { auto it = m_poses.find(e.index()); if (it != m_poses.end() && i < it->second.nodes.size()) out = m_world->matrix(e) * it->second.nodes[i]; else { Pose p; restPose(a->data, p); out = m_world->matrix(e) * p.nodes[i]; } return true; } return false;
}
} // namespace core
