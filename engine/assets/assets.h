// Core Engine - asset manager. Everything is referenced by its project relative path, cooked on first use into <project>/.core/cache and
// loaded on background threads. Special paths: "core:cube" (sphere, plane, cylinder, cone, capsule, torus, grid<N> = plane of N x N cells for shaders that move vertices) and "mem:<name>" for assets created by code.
#pragma once
#include "assets/model.h"
#include <mutex>
#include <set>
#include "render/gpu_table.h"
#include "scene/reflect.h"
#include "../../shaders/shared.h"

namespace core {
enum class AssetState : u8 { Loading, Ready, Failed };
struct TextureAsset { string path; TextureUsage usage = TextureUsage::Color; AssetState state = AssetState::Loading; string error; rhi::Texture tex; float4 average; bool alpha = false; f32 lodOffset = 0; u32 version = 0; u64 sourceTime = 0; f64 touched = 0; bool asleep = false, exact = false; /* wanted by more than materials: never made smaller */ u32 fullSize = 0; };
struct MaterialAsset { string path; MaterialDesc desc; u32 id = 0; u32 flags = 0; TextureAsset* textures[4] = {}; vector<TextureAsset*> extra; /* of the project shader */ bool embedded = false, missing = false, asleep = false; u64 sourceTime = 0; u32 version = 0; f64 touched = 0; };
struct AccelBlock { u32 page = ~0u; u64 offset = 0, size = 0; D3D12_GPU_VIRTUAL_ADDRESS va = 0; };
struct ModelLodGpu { u32 mesh = 0, shadow = ~0u; /* what shadow maps draw, of plants only */ enum : u8 { None, Queued, Built } blasState = None; AccelBlock blas; };
struct ModelAsset {
    string path; AssetState state = AssetState::Loading; string error; ModelData data; // data.geometry is empty after the upload
    rhi::Buffer buffer; vector<MaterialAsset*> materials; vector<vector<ModelLodGpu>> lods; // [mesh][lod]
    vector<std::pair<u32, u32>> geometryRanges; u32 version = 0; u64 sourceTime = 0, importTime = 0, content = 0; vector<std::pair<string, u64>> files; /* textures and other files the model refers to, with their times */ bool loading = false, asleep = false; /* not in memory; asking for it again loads it */ f64 touched = 0;
};

namespace assets {
struct Config { string projectDir, cacheDir; bool packaged = false; };
CORE_API void init(const Config& c);
CORE_API void shutdown();
CORE_API const Config& config();

CORE_API ModelAsset* model(string_view path);       // never null; starts loading when needed
CORE_API TextureAsset* texture(string_view path, TextureUsage usage);
CORE_API MaterialAsset* material(string_view path); // .mat files
CORE_API void setMaterial(MaterialAsset* m, const MaterialDesc& d); // live edit
CORE_API bool saveMaterial(string_view path, const MaterialDesc& d);
CORE_API const ComponentType& materialType(); // reflection of MaterialDesc

// Assets made by code. Replacing an existing name updates everything that uses it.
CORE_API ModelAsset* buildModel(string_view name, ImportScene scene); // returns the asset for "mem:<name>"
CORE_API ModelAsset* buildModel(string_view name, std::function<ImportScene()> make, u64 key = 0); // make runs on a background thread. key: says what comes out of it; the same is not made twice, not even at the next start
CORE_API TextureAsset* buildTexture(string_view name, Image image, TextureUsage usage);
CORE_API TextureAsset* updateTexture(string_view name, u32 width, u32 height, span<const float4> texels); // new contents in the next picture
CORE_API TextureAsset* updateTexture(string_view name, u32 width, u32 height, span<const u32> rgba8);
void uploadUpdates(rhi::Cmd& c); // engine side, at the start of a frame
CORE_API MaterialAsset* buildMaterial(string_view name, const MaterialDesc& d);

CORE_API void pump();            // main thread, once per frame: publishes finished loads
CORE_API u32 pending();          // loads in flight
CORE_API string importing();     // the file that was taken last to be imported
CORE_API void waitAll();         // blocks until everything requested so far is ready
// Memory: what nothing uses any more can leave the graphics card. The next model(), texture() or material() with that path loads it again.
struct MemoryUse { u64 models = 0, textures = 0; u32 modelCount = 0, textureCount = 0, asleep = 0, textureLimit = 0; };
CORE_API MemoryUse memoryUse();
CORE_API u64 release(const std::function<bool(const string& path)>& inUse, f32 idle, u64 want = ~0ull); // idle: seconds since something asked for it; returns bytes
CORE_API void limitTextures(u32 size); // longest side of the textures of materials, 0 = as they are; loads what changes again
CORE_API u32 checkChanges();     // hot reload of changed source files
CORE_API vector<ModelAsset*> takeChangedModels(); // became ready or were reloaded since the last call
CORE_API bool readGeometry(string_view modelPath, ModelData& out); // CPU copy for physics; blocking
CORE_API string sourcePath(string_view assetPath);
CORE_API const char* kindOf(string_view path); // "model", "texture", "material", "audio", "scene", "" by extension
struct PackJob { string name; std::function<bool(string&)> run; f32 weight = 1; /* about how long it takes, for the progress bar */ }; struct PackResult { std::mutex mutex; std::set<string> files; Json models = Json::object(), textures = Json::object(); };
vector<PackJob> package(const vector<string>& models, const vector<std::pair<string, TextureUsage>>& textures, const string& outDir, std::shared_ptr<PackResult> result); bool packageEnd(const string& outDir, const PackResult& result); // work for a finished game; the jobs may run at the same time

extern GpuTable<gpu::Mesh> g_meshes; extern GpuTable<gpu::Geometry> g_geometries; extern GpuTable<gpu::Material> g_materials; struct ParamBlock { u32 v[32]; }; extern GpuTable<ParamBlock> g_params; // by material id, only filled for project shaders
extern u32 g_materialFlagsVersion; // counts changes that need new instance data (opaque to masked, vertex functions)
extern u32 g_materialLook; // counts changes of what materials send back or give off
extern u32 g_emissiveVersion; // counts changes to emissive materials; 0 = nothing glows
void syncTables(rhi::Cmd& c);
void releaseBlas(AccelBlock& b); // implemented by the render scene
} // namespace assets
} // namespace core
