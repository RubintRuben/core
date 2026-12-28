// Core Engine - Dear ImGui on the engine's bindless renderer.
#pragma once
#include "rhi/rhi.h"
#ifndef IMGUI_API
#define IMGUI_API __declspec(dllimport)
#endif
#include "imgui.h"

namespace core::gui {
CORE_API void init(void* hwnd, f32 dpiScale); // hwnd may be null (headless)
CORE_API void shutdown();
CORE_API void newFrame(u32 w, u32 h, f32 dt);
CORE_API void endFrame();                                     // finishes the ImGui frame
CORE_API void render(rhi::Cmd& c, rhi::Texture& target, bool clear); // may be called for several targets
CORE_API ImTextureID texture(const rhi::Texture& t, bool linear = false, bool opaque = false);
CORE_API bool message(void* hwnd, u32 msg, u64 w, i64 l);
CORE_API ImFont* font(int weight = 0); // 0 regular (with icons), 1 semibold, 2 monospace
CORE_API extern f32 g_scale;           // DPI scale
} // namespace core::gui
