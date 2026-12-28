// Core Engine - NVIDIA DLSS through NGX: Super Resolution (upscaling) and Ray Reconstruction (denoising + upscaling).
#pragma once
#include "rhi/rhi.h"

namespace core::dlss {
enum class Quality : i32 { DLAA, Quality, Balanced, Performance, UltraPerformance };
struct Inputs {
    rhi::Texture *color, *output, *depth, *motion; f32 jitterX, jitterY; bool reset; f32 frameMs; f32 exposure; rhi::Texture* exposureTex; rhi::Texture* reactive = nullptr; /* 1 = trust the current frame, for things without motion vectors */
    rhi::Texture *diffuseAlbedo = nullptr, *specularAlbedo = nullptr, *normalRoughness = nullptr, *specularHit = nullptr; mat4 worldToView, viewToClip; // Ray Reconstruction only
};
void init(const string& dllDir); void shutdown(); // init returns at once and works in the background; until then nothing is available
void wait();          // until init has finished
bool available();     // Super Resolution
bool rrAvailable();   // Ray Reconstruction
const string& status();
bool renderSize(Quality q, u32 outW, u32 outH, u32& w, u32& h);
bool evaluate(rhi::Cmd& c, bool rayReconstruction, Quality q, bool lightModel, const Inputs& in); // descriptor heap and root signature must be rebound afterwards
void release(); // frees the features, waits for the GPU
} // namespace core::dlss
