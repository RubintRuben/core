// Core Engine - projects and the game code module.
//   <project>/project.json   name, start scene, window and render settings
//   <project>/scenes/*.scene, <project>/assets/**, <project>/src/*.cpp (game code, compiled to .core/build/Game.dll)
#pragma once
#include "render/renderer.h"

namespace core {
struct Project { string dir, name = "Game", startScene = "scenes/main.scene"; u32 width = 1600, height = 900; bool fullscreen = false, vsync = true; RenderSettings render; vector<string> include; /* extra asset paths for packaging */ Json input = Json::object(); /* {"jump": "Space PadA", "steer": "D -A PadLX"} */ string file() const { return dir + "/project.json"; } };
CORE_API bool loadProject(string_view dir, Project& p, string& error);
CORE_API bool saveProject(const Project& p);
CORE_API bool createProject(string_view dir, string_view name, string& error); // starter scene, example component, CLAUDE.md
CORE_API string licenses(const string& thirdParty); // of everything inside the engine
CORE_API string engineDir();
CORE_API string notTheGame(); // what somebody reads who got a program of the engine instead of a game // folder that holds bin, engine, shaders
CORE_API string projectsDir(); // C:/Users/<name>/CoreProjects: where new projects go; the editor lists what is in it
CORE_API string projectPath(string_view nameOrPath, bool create = false); // "My Game" -> the project of that name in projectsDir(), unless the current folder has it; anything with a slash is an ordinary path

struct GameModule { // hot reloadable Game.dll
    void* dll = nullptr; u64 sourceTime = 0; u32 counter = 0; string log; bool failed = false;
    CORE_API bool hasSource(const string& dir) const; CORE_API u64 newestSource(const string& dir) const;
    CORE_API bool build(const string& dir);               // compiles when needed; blocking, thread safe with respect to load
    CORE_API bool load(const string& dir, bool packaged); // registers the game's components
    CORE_API void unload();                               // the world must be empty
};
} // namespace core
