// New versions of an installed engine: looks at the releases on GitHub, downloads the files that changed, swaps them and starts the program again.
#pragma once
#include "base/base.h"

namespace core::update {
enum class Stage { Idle, Checking, None, Available, Loading, Ready, Failed };
struct Status { Stage state = Stage::Idle; string version, notes, error; f32 progress = 0; u64 bytes = 0; };
CORE_API bool installed();              // made by the installer; a folder with the sources of the engine is never touched
CORE_API void check();                  // in the background
CORE_API void download();               // only what differs from the files on this computer
CORE_API Status status();
CORE_API bool apply(const string& arguments, string& error); // after Ready: swaps the files and starts the new editor. End this program right after it
CORE_API void cleanUp();                // at the start: throws away what an update left behind
CORE_API bool newer(string_view a, string_view b); // "0.10.0" is newer than "0.9.2"
} // namespace core::update
