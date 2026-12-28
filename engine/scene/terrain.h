// Core Engine - terrain data: heights and painted layers in one .terrain file. The Terrain component shows it, physics and foliage follow it.
#pragma once
#include "scene/components.h"

namespace core {
struct CORE_API TerrainData {
    static constexpr u32 kBlock = 64; // cells per side of a chunk
    string path, error; u32 n = 0; /* samples per side: blocks * 64 + 1 */ f32 size = 1000; /* metres per side */ vector<f32> h; /* metres, row by row from -x -z */ vector<u8> paint; /* 4 layers per sample */ vector<u32> version; /* per block */ u32 edits = 0, paintEdits = 0; bool modified = false;
    u32 blocks() const { return n > 1 ? (n - 1) / kBlock : 0; } f32 cell() const { return size / f32(n - 1); } f32 at(i32 x, i32 z) const { return h[size_t(clamp(z, 0, i32(n) - 1)) * n + size_t(clamp(x, 0, i32(n) - 1))]; }
    f32 height(f32 x, f32 z) const; float3 normal(f32 x, f32 z) const; f32 layer(u32 l, f32 x, f32 z) const; // local position, the middle of the terrain is 0,0
    void touched(i32 x0, i32 z0, i32 x1, i32 z1); // after writing samples yourself
};
struct PlantSpot { float3 position, up; f32 scale, turn; u32 variant; u8 fade, phase; };
namespace terrain {
    CORE_API std::shared_ptr<TerrainData> get(string_view path); // cached; never null, see error
    CORE_API bool save(TerrainData& t); CORE_API void unload(); CORE_API vector<std::shared_ptr<TerrainData>> modified(); CORE_API void beginPlay(); CORE_API void endPlay(); // what the game digs is gone after stop
    CORE_API std::function<Json()> changes(); CORE_API void applyChanges(const Json& c); // what was dug since beginPlay, for saved games; the function may run on another thread
    CORE_API std::shared_ptr<TerrainData> generate(string_view path, const Json& options, string& error); // options as in the terrain.generate command
    // mode: raise (strength in metres), flatten and smooth and noise (strength 0..1), set (height = strength). Positions in local metres, falloff 0..1 = soft part of the radius
    CORE_API bool sculpt(TerrainData& t, string_view mode, f32 x, f32 z, f32 radius, f32 strength, f32 falloff = .7f); CORE_API void paint(TerrainData& t, u32 layer, f32 x, f32 z, f32 radius, f32 strength, f32 falloff = .5f);
    CORE_API void scatter(const Foliage& f, const TerrainData& t, float3 base, u32 variants, float2 lo, float2 hi, vector<PlantSpot>& out); // the plants of a Foliage in a rectangle in terrain space, always the same
    CORE_API bool height(World& w, float3 p, f32& y, float3* normal = nullptr); // ground below or above a point in the world; false beside every terrain
}
} // namespace core
