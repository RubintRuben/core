// Core Engine - immediate mode 2D interface for games: HUD, menus. Call from update(); everything is redrawn every frame.
// Units: the view is always 1080 units high, the width follows the aspect ratio, so layouts look the same at every resolution.
#pragma once
#include "base/math.h"

namespace core::ui {
enum class Align : u8 { Left, Center, Right };
struct Style { float4 color{1, 1, 1, 1}; f32 size = 28; Align align = Align::Left; bool bold = false; bool shadow = true; };
CORE_API float2 screen();                          // size of the view in UI units: (1920, 1080) on 16:9
CORE_API float2 at(f32 x, f32 y, float2 offset = {}); // anchor: (0, 0) top left, (0.5, 0.5) centre, (1, 1) bottom right
CORE_API void text(float2 pos, string_view s, const Style& st = {});
CORE_API float2 textSize(string_view s, f32 size = 28, bool bold = false);
CORE_API void rect(float2 pos, float2 size, float4 color, f32 rounding = 0);
CORE_API void frame(float2 pos, float2 size, float4 color, f32 thickness = 2, f32 rounding = 0);
CORE_API void line(float2 a, float2 b, float4 color, f32 thickness = 2);
CORE_API void circle(float2 center, f32 radius, float4 color, f32 thickness = 0); // 0 = filled
CORE_API void image(string_view path, float2 pos, float2 size, float4 tint = {1, 1, 1, 1});
CORE_API void bar(float2 pos, float2 size, f32 value01, float4 color, float4 background = {0, 0, 0, 0.45f});
CORE_API bool button(string_view label, float2 pos, float2 size, bool enabled = true); // true on click
CORE_API bool toggle(string_view label, float2 pos, float2 size, bool& value); CORE_API bool slider(string_view label, float2 pos, float2 size, f32& value, f32 lo, f32 hi, f32 step = 0, string_view shown = {}); CORE_API bool choice(string_view label, float2 pos, float2 size, i32& value, const vector<string>& options); // true when changed
CORE_API bool field(string_view label, float2 pos, float2 size, string& value, size_t longest = 64); // a line to write into, at most `longest` letters, after a click or Enter on it; true when changed. ui::writing() is true meanwhile: leave the keys of the game alone
CORE_API bool writing();
// The text of a slider is its value; `shown` replaces it
// Buttons and the three above also work with arrow keys, Enter and the gamepad: the nearest one in that direction gets the focus
CORE_API f32 paragraph(string_view s, float2 pos, f32 width, const Style& st = {}); // breaks lines, answers the height; with Align::Center pos is the middle of the first line
CORE_API bool tabs(float2 pos, float2 size, i32& value, const vector<string>& names); // a row of buttons, one of them is on
CORE_API bool settingsMenu(float2 pos, float2 size); // three pages, kept with game::setOption: picture (rays or fast light, upscaler, resolution, shadows, full screen...), sound, controls (every action of project.json gets another key); about 900 x 800. False when the player leaves it. "mouse" (0.2..3) and "invertY" are options for the game to read, "showFps" is drawn by the engine
CORE_API bool hovered(float2 pos, float2 size);
CORE_API float2 mouse();                           // in UI units
CORE_API bool project(float3 world, float2& out);  // world position to UI units; false when behind the camera
// engine side
CORE_API void begin(float2 viewPixels, float2 mousePixels, const mat4& worldToClip); CORE_API void replay(void* drawList, float2 origin, f32 dpi);
} // namespace core::ui
