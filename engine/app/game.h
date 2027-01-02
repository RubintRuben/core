// Core Engine - services for game code that belong to the running application.
#pragma once
#include "scene/world.h"

namespace core::game {
CORE_API void loadScene(string_view path);   // "scenes/level2.scene"; takes effect at the end of the frame
CORE_API void restart();                     // reloads the current scene
CORE_API void quit();                        // closes the game (stops play mode in the editor)
CORE_API const string& currentScene();
CORE_API Entity spawn(World& w, string_view prefabOrModel, float3 position, quat rotation = {}); // a .prefab file, a model file or core:<shape>
CORE_API f32 time(); CORE_API void setTimeScale(f32 s); CORE_API f32 timeScale(); // seconds since play started; 0 = paused
struct BoneRest { string name; i32 parent = -1; float3 position; quat rotation; }; CORE_API const vector<BoneRest>& bones(World& w, Entity e); // of its model at rest, in the space of the entity; empty until the model is loaded. Move them with the component Skeleton
CORE_API Entity camera();                    // the active camera entity
CORE_API void cameraRay(float2 uiPos, float3& origin, float3& direction); // position in ui units, e.g. ui::mouse()
// The whole state of the running scene: everything that differs from the scene file, also in SubScenes and in the terrain. Own components are saved by their registered fields.
CORE_API bool saveGame(string_view name, const Json& data = {}); CORE_API bool loadGame(string_view name); // both work in the background; the loaded game appears when it is ready. While its start() functions run, World::restored is true
CORE_API bool saving(); CORE_API bool loading(); CORE_API const Json& saveData(); CORE_API void setSaveData(Json data); // `data`: whatever belongs to the game and not to an entity, kept from scene to scene
CORE_API Json saves(); CORE_API bool deleteSave(string_view name); // [{name, date (seconds since 1970), scene, time, data}], the newest first
CORE_API bool save(string_view name, const Json& data); CORE_API Json load(string_view name); // a small file of your own in Documents/My Games/<project>
CORE_API const Json& option(string_view key); CORE_API void setOption(string_view key, const Json& value); // applied and kept: fullscreen, vsync, render {RenderSettings}, volume {bus: 0..1}, input {action: "Space PadA"}, language; and any of your own
CORE_API const string& tr(const string& key); CORE_API const string& language(); // the text from lang/<language>.json, or the key itself
CORE_API void shake(f32 strength, f32 seconds = .5f); CORE_API void cut(); CORE_API bool inCutscene(); // camera shake, 1 = strong; cut: the camera jumped, do not blend with the last picture
CORE_API void setQuality(i32 dlssMode); // 0 native (DLAA), 1 quality, 2 balanced, 3 performance, 4 ultra performance
} // namespace core::game
