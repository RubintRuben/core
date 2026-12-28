// Core Engine - video files (mp4, wmv, mov, avi: whatever Windows can decode) as textures. Use the path like any picture: in a material, a Sprite or ui::image.
// Without play() it loops silently, like a screen in the world. A Timeline shows one on the whole picture: "video": [[0, "assets/intro.mp4"]]
#pragma once
#include "assets/assets.h"

namespace core::video {
CORE_API bool isVideo(string_view path);
CORE_API void play(string_view path, bool loop = false, f32 volume = 1); // from the start, with its sound (bus "voice")
CORE_API void stop(string_view path);
CORE_API bool playing(string_view path); // true from play() to the last picture
CORE_API f32 time(string_view path); CORE_API f32 length(string_view path); CORE_API float2 size(string_view path); // 0 until the file is open
// engine side
bool open(const string& path, rhi::Texture& tex, u64& ticket, string& error); // background thread
void update(f32 dt); void upload(rhi::Cmd& c); void shutdown();
} // namespace core::video
