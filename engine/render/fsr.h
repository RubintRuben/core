// Core Engine - AMD FSR upscaling through the FidelityFX API. Works on every D3D12 card; the library picks the newest version the card can run.
#pragma once
#include "rhi/rhi.h"

namespace core::fsr {
struct Inputs { rhi::Texture *color, *output, *depth, *motion, *exposureTex; f32 jitterX, jitterY; bool reset; f32 frameMs, exposure, nearPlane, fovY, sharpness; rhi::Texture* reactive = nullptr; };
void init(const string& dllDir); void shutdown(); // the libraries are loaded by the first evaluate()
bool available();       // false when the libraries are missing or failed once
const string& version(); // e.g. "4.1.2", empty until it ran
bool evaluate(rhi::Cmd& c, const Inputs& in); // descriptor heap and root signature must be rebound afterwards
void release();         // frees the context, waits for the GPU
} // namespace core::fsr
