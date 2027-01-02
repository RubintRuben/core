// Core Engine - CPU side of terrain and foliage; RenderScene turns the result into instances.
#pragma once
#include "assets/assets.h"
#include "assets/custom.h"
#include "scene/terrain.h"

namespace core {
MaterialAsset* natureMaterial(const string& model, const string& slot);
class Landscape : NoCopy {
public:
    static constexpr u32 kPhases = 3; // shared moving copies per plant, each with its own swing
    struct Chunk { ModelAsset* model = nullptr; u32 version = 0; u8 level = 0; };
    struct Ground { Entity entity; string name; /* of its models and textures */ std::shared_ptr<TerrainData> data; vector<Chunk> chunks; MaterialAsset* material = nullptr; string materialPath; u32 materialVersion = 0, paintEdits = ~0u; bool seen = false, ready = false; };
    struct Cell { i32 x = 0, z = 0; u32 first = 0, count = 0, version = 0, paint = 0; f32 distance = 0; u8 ring = 0xFF; };
    struct Plants { Entity entity, on; std::shared_ptr<TerrainData> ground; vector<string> variants; vector<u32> parts; hash_map<u64, Cell> cells; u64 key = 0; f32 cell = 8, radius = 0; bool seen = false, waiting = false; };
    struct Slot { float4 world[3]; f32 scale = 1, distance = 0; Plants* model = nullptr; u32 plants = 0; u16 variant = 0, part = 0; u8 fade = 0, phase = 0, step = 0; /* distance in steps */ bool shown = false; };
    bool hurry = false; /* a level opens and nobody sees it yet: everything at once */ void clear(); bool updateGround(World& w, float3 eye); bool updateFoliage(World& w, float3 eye, vector<u32>& dirty); // dirty: slots to write again
    hash_map<u32, Ground>& grounds() { return m_terrain; } const vector<Slot>& slots() const { return m_slots; } u32 used() const { return m_used; } u32 count() const { return m_count; } void refresh() { m_all = true; }
private:
    MaterialAsset* groundMaterial(Entity e, const Terrain& c, const TerrainData& t, Ground& g); u32 alloc(u32 n); void drop(Cell& c, vector<u32>& dirty); void fillCell(World& w, Plants& p, const Foliage& f, Cell& c, vector<u32>& dirty);
    hash_map<u32, Ground> m_terrain; hash_map<u32, Plants> m_foliage; vector<Slot> m_slots; RangeAllocator m_free; u32 m_used = 0, m_count = 0; bool m_all = false;
};
} // namespace core
