// Core Engine - project shaders: .hlsl files that materials refer to. See shaders/include/custom.hlsl for what they can do.
#pragma once
#include "base/json.h"

namespace core::custom {
enum class Type : u8 { Float, Float2, Float3, Float4, Color, Int, Texture, NormalMap, DataMap };
struct Param { string name; Type type = Type::Float; u32 offset = 0; /* in floats */ Json def; f32 lo = -1e30f, hi = 1e30f; string tip; };
struct Shader { string path, file; u32 id = 0; vector<Param> params; bool surface = false, alpha = false, vertex = false, shared = false; /* "//! shared": copies may move alike */ string about, error; u64 time = 0; };
CORE_API Shader* get(string_view path);  // project relative, or core:<name> for the ones in shaders/materials; never null, see error
CORE_API const vector<std::unique_ptr<Shader>>& all(); const Shader* byId(u32 id);
CORE_API Json describe(const Shader& s); // parameters with type, default, range and tip
CORE_API bool update(bool look, bool loading = false); // rereads changed files and starts the compiler when something is new; true when materials have to be uploaded again
CORE_API u32 pending();                  // new shaders that are not in use yet
void init(const string& projectDir, const Json* packaged); void shutdown(); Json package(); // what a packaged game needs instead of the source
} // namespace core::custom
