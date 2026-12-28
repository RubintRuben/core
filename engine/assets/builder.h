// Core Engine - assets made by code. Use the returned path in MeshRenderer: r.model.path = mesh.build("terrain").
#pragma once
#include "assets/model.h"

namespace core {
struct MeshBuilder { // one entry per material slot; normals and tangents are generated when missing
    ImportMesh mesh; MeshBuilder() { mesh.prims.resize(1); }
    u32 vertex(float3 p, float2 uv = {}, u32 slot = 0) { auto& m = prim(slot); m.positions.push_back(p); m.uvs.push_back(uv); return u32(m.positions.size() - 1); }
    void triangle(u32 a, u32 b, u32 c, u32 slot = 0) { auto& i = prim(slot).indices; i.push_back(a); i.push_back(b); i.push_back(c); } // counter clockwise = front
    void quad(float3 a, float3 b, float3 c, float3 d, u32 slot = 0, float2 uvScale = {1, 1}) { u32 i = vertex(a, {0, uvScale.y}, slot); vertex(b, {uvScale.x, uvScale.y}, slot); vertex(c, {uvScale.x, 0}, slot); vertex(d, {0, 0}, slot); triangle(i, i + 1, i + 2, slot); triangle(i, i + 2, i + 3, slot); }
    ImportPrimitive& prim(u32 slot) { while (mesh.prims.size() <= slot) mesh.prims.emplace_back(); mesh.prims[slot].material = i32(slot); return mesh.prims[slot]; }
    CORE_API string build(string_view name); // uploads on a background thread, returns "mem:<name>"; calling it again replaces the mesh
};
CORE_API string buildMaterial(string_view name, const MaterialDesc& d);              // returns "mem:<name>"; call again to change it live
CORE_API string buildTexture(string_view name, Image image, TextureUsage usage = TextureUsage::Color);
CORE_API string updateTexture(string_view name, u32 width, u32 height, span<const u32> rgba8); // the same with 8 bits, red in the lowest byte, as in a painting program: a shader reads it with `texture` as a colour. For screens and drawings, a megapixel takes 0.3 ms
CORE_API string updateTexture(string_view name, u32 width, u32 height, span<const float4> texels); // linear 16 bit floats that change every frame (water, maps, painting): cheap, no mips. Use the path as a datamap parameter
CORE_API MaterialDesc materialDesc(string_view path);                                // current values of a .mat or mem: material
CORE_API void preload(string_view path);                                             // starts loading a model, material, texture or sound early
CORE_API bool assetsLoaded();                                                        // nothing is loading any more
} // namespace core
