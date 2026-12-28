// WAV to FLAC for finished games.
#pragma once
#include "base/base.h"

namespace core::audio_files {
CORE_API bool toFlac(span<const u8> wav, vector<u8>& out); // false: not a 16 bit WAV with one or two channels, leave it as it is
} // namespace core::audio_files
