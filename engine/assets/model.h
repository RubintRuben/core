// Core Engine - cooked model data. A .cmodel file is this structure flattened; geometry is one blob that goes to the GPU unchanged.
#pragma once
#include "assets/image.h"
#include "base/json.h"

namespace core {
struct MaterialDesc { // authoring parameters, also the content of .mat files
    string name; float4 baseColor{1, 1, 1, 1}; float3 emissive{0, 0, 0}; f32 emissiveStrength = 1; f32 metallic = 0, roughness = .5f, normalScale = 1, transmission = 0, ior = 1.5f, clearcoat = 0, clearcoatRoughness = .05f, alphaCutoff = .5f; float3 attenuation{0, 0, 0};
    i32 alphaMode = 0; // 0 opaque, 1 mask, 2 blend
    bool doubleSided = false, unlit = false; float2 uvScale{1, 1}, uvOffset{0, 0};
    string shader; Json params = Json::object(); // project shader and the values of its parameters; not used by materials inside models
    string baseTexture, normalTexture, ormTexture, emissiveTexture; // paths: project relative, or cooked cache files ("@<hash>") for textures embedded in models
};
struct ModelLod { u32 meshletOffset, meshletCount, meshletVertexOffset, meshletTriangleOffset; u32 firstGeometry, geometryCount; f32 error; u32 triangles, firstVertex, vertices; /* end of the range; only the first ones are used: they are sorted by the coarsest level that needs them */ };
struct ModelGeometry { u32 positionOffset, attribOffset, indexOffset, indexCount; u32 vertexCount, submesh, material, firstVertex, ownVertices, loose; /* > 0: a range that no other geometry uses */ f32 area; float4 ball; /* what lies around it: a glowing part of a large thing is a small lamp */ float4 box; /* half its size; w > 0: it fills that box so well (1 = it is one) that it shines like it */ i32 front = 0; /* one flat face: the axis it looks along, 1 to 3, negative = backwards */ };
struct ModelMesh { string name; AABB bounds; float4 sphere; vector<ModelLod> lods, rays; /* plants: what rays and shadow maps see at each level */ vector<ModelGeometry> geometries; u32 submeshes = 0, vertexCount = 0, positionOffset = 0, attribOffset = 0, skinOffset = ~0u, rayStep = 0; /* leaves of plants are this much coarser there */ u32 rayLod(u32 l) const { return min(l + rayStep, u32(lods.size()) - 1); } const ModelLod& ray(u32 l) const { return rays.empty() ? lods[l] : rays[l]; } };
struct ModelPart { u32 mesh = 0; i32 node = -1; i32 skin = -1; mat4 transform; };
struct ModelNode { string name; i32 parent = -1; float3 t; quat r; float3 s{1, 1, 1}; };
struct ModelSkin { vector<i32> joints; vector<mat4> inverseBind; };
struct AnimChannel { i32 node = -1; u8 path = 0; /* 0 translation, 1 rotation, 2 scale */ vector<f32> times; vector<float4> values; };
struct AnimClip { string name; f32 duration = 0; vector<AnimChannel> channels; float3 stride; /* metres per second that a clip on the spot stands for; root motion adds it */ };
struct ModelLight { string name; mat4 transform; u8 type; float3 color; f32 intensity; f32 range; f32 inner, outer; };
struct ModelData {
    vector<ModelMesh> meshes; vector<ModelPart> parts; vector<ModelNode> nodes; vector<ModelSkin> skins; vector<AnimClip> clips; vector<MaterialDesc> materials; vector<ModelLight> lights; AABB bounds; vector<u8> geometry; u64 triangleCount = 0;
};
CORE_API bool writeModel(string_view path, const ModelData& m);
u32 modelFormat(); // version of the cooked files
CORE_API bool readModel(string_view path, ModelData& m);
CORE_API bool readModel(span<const u8> bytes, ModelData& m);

// ---- import -----------------------------------------------------------------------------------------------------
struct ImportTexture { string path; vector<u8> bytes; string hint; bool operator==(const ImportTexture& o) const { return path == o.path && bytes.size() == o.bytes.size() && bytes == o.bytes; } };
struct ImportMaterial {
    MaterialDesc desc; i32 base = -1, normal = -1, metalRough = -1, rough = -1, metal = -1, occlusion = -1, emissive = -1, opacity = -1; bool glossiness = false; // glossiness: rough texture stores 1 - roughness
    bool flipGreen = false; // DirectX style normal map
};
struct ImportPrimitive { i32 material = -1; vector<float3> positions, normals; vector<float4> tangents; vector<float2> uvs; vector<u32> joints, weights; vector<u32> indices; }; // joints/weights: 4 x u8
struct ImportMesh { string name; vector<ImportPrimitive> prims; };
struct ImportScene { vector<ImportMesh> meshes; vector<ModelPart> parts; vector<ModelNode> nodes; vector<ModelSkin> skins; vector<AnimClip> clips; vector<ImportMaterial> materials; vector<ImportTexture> textures; vector<ModelLight> lights; vector<string> files; /* other files the geometry came from, such as .bin and .mtl */ };

CORE_API bool isModelExtension(string_view ext);
CORE_API bool importScene(string_view path, ImportScene& out, string& error); // any supported format
CORE_API bool makePrimitive(string_view name, ImportScene& out);              // cube, sphere, plane, cylinder, cone, capsule, torus
// Turns an imported scene into GPU ready data. Textures are written to cacheDir as <hash>.ctex.
CORE_API bool cookModel(ImportScene& s, const string& sourceDir, const string& cacheDir, ModelData& out, string& error);
} // namespace core
