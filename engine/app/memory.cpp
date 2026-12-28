// Graphics memory: assets that nothing uses leave when the card is nearly full, and after that the textures of materials become smaller, long before anything fails.
#include "app/app.h"
#include <unordered_set>

namespace core {
static void texts(const Json& j, std::unordered_set<u64>& out) { if (j.isString()) out.insert(hashString(j.str())); for (auto& i : j.items()) texts(i, out); }
u64 App::trimMemory(f32 idle, u64 want) {
    std::unordered_set<u64> used; auto add = [&](const string& s) { if (!s.empty()) used.insert(hashString(s)); }; texts(world.settings, used); const u32 ground = componentId<Terrain>();
    world.eachComponent([&](const ComponentType& t, const void* c, Entity e) { if (t.id == ground) add(format("mem:terrain/%u", e.index())); for (auto& f : t.fields) { const u8* p = static_cast<const u8*>(c) + f.offset; switch (f.type) { case FieldType::Asset: add(reinterpret_cast<const AssetRef*>(p)->path); break; case FieldType::AssetList: for (auto& a : *reinterpret_cast<const vector<AssetRef>*>(p)) add(a.path); break; case FieldType::String: add(*reinterpret_cast<const string*>(p)); break; case FieldType::Lines: for (auto& s : *reinterpret_cast<const vector<string>*>(p)) add(s); break; case FieldType::Data: texts(*reinterpret_cast<const Json*>(p), used); break; default: break; } } });
    renderer->scene().trim(); return assets::release([&](const string& p) { if (p.rfind("mem:terrain/", 0) == 0) return used.count(hashString(string_view(p).substr(0, p.find('/', 12)))) != 0; return used.count(hashString(p)) != 0; }, idle, want);
}
void App::manageMemory() {
    if (timeSeconds() < m_memoryNext || !hasProject()) return; m_memoryNext = timeSeconds() + 1; u64 used, budget; rhi::memoryUsage(used, budget); if (vramLimitMB) budget = min(budget, u64(vramLimitMB) << 20); if (!budget) return; if (used < budget / 100 * 85) { const auto use = assets::memoryUse(); if (m_autoLimit && use.textureLimit == m_autoLimit && used + use.textures * 3 < budget / 100 * 75) { const u32 next = m_autoLimit >= 2048 ? 0 : m_autoLimit * 2; CORE_INFO("there is room again: textures up to %u pixels", next ? next : 16384); assets::limitTextures(m_autoLimit = next); m_memoryNext += 10; } return; } const u64 freed = trimMemory(5, used - budget / 100 * 75); m_memoryNext = timeSeconds() + 4;
    if (freed > (8ull << 20)) { CORE_INFO("graphics memory nearly full: unloaded %.0f MB of unused assets", f64(freed) / 1048576); return; } if (used < budget / 100 * 92) { m_memoryNext += 15; return; }
    const u32 limit = assets::memoryUse().textureLimit, next = limit ? limit / 2 : 2048; if (next < 256) { if (!m_memoryWarned) CORE_WARN("the graphics card is full: %.0f of %.0f MB in use", f64(used) / 1048576, f64(budget) / 1048576); m_memoryWarned = true; m_memoryNext += 30; return; } CORE_WARN("graphics memory is full (%.0f of %.0f MB): textures are now at most %u pixels wide", f64(used) / 1048576, f64(budget) / 1048576, next); assets::limitTextures(m_autoLimit = next);
}
} // namespace core
