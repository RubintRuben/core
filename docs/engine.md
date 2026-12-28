# Changing the engine

`core.cmd setup` (once, downloads the libraries) · `core.cmd build` · `core.cmd test [name...]` (7 minutes, one graphics process at a time; read `tests/run.py` for examples of every feature). A running editor or game locks the DLL. Shaders are compiled at run time and cached, a C++ build is not needed for them. Needs Visual Studio C++ tools, CMake, Python 3 with numpy and Pillow for the tests, Blender only for .blend.

```
engine/base      math, files, json, jobs, log          engine/scene    world, components, reflect, terrain, streaming, timeline
engine/rhi       D3D12: resources, shaders, ray tracing engine/physics nav audio ui platform
engine/assets    import, cook, textures, materials, custom shaders, video, built in models
engine/render    renderer (frame), scene (instances, skinning), particles, effects, landscape, sprites, dlss, fsr
engine/app       app (loop, undo), commands, project, services (saves, options), memory, package
shaders/         HLSL; shared.h is included by C++ and HLSL        editor/ runtime/ tools/cli/ tests/
```

Frame without rays (`lighting=Fast`): culling → shadow maps (`Shadows` in render/outdoors.cpp, one atlas: cascades of the sun, the view from above for sky light and rain, faces of lamps; cut-outs are drawn from the light away, and the two finest cascades leave out what is far above, which the next one has anyway) → occlusion (sun) → probes (as below, but `look` follows the picture instead of rays) → passes/fast.hlsl → the rest as below. What the picture does not show comes from 64x32x64 cells around the camera (include/shadow.hlsl): `openness` = which part of the sky a place sees, learned from one depth picture per frame out of 64 directions (passes/skyopen.hlsl), `glowOnTheWay` = light of surfaces that the camera has seen.
Frame: culling → mesh shaders → visibility buffer → decals → G-buffer → sun (passes/sun.hlsl: one ray per pixel, or the shadow maps, then a filter exactly as wide as the penumbra; x = light, y = distance to what hides it) → light tiles → light of the lamps (ReSTIR) → indirect light (passes/gather.hlsl: probes for 8x8 pixels with 8x8 directions each, rays end in the hash grid radiance cache; probes on leaves keep a longer memory, skip leaves close to them, and pixels that find no history of their own between leaves take one from the neighbourhood) → reflections → DLSS Ray Reconstruction or own denoiser → fog (64 layers; bounced light in the air comes from cells of the same cache, every fourth is renewed per frame, all of them in the first 24 frames after a cut. Rays upward ignore leaves, `traceRoof`: hundreds of leaf tests on one ray can hang the graphics card) → particles → upscaler → depth of field, motion blur → exposure, bloom, tone mapping.

- New component: struct in `scene/components.h`, `CORE_DECLARE_COMPONENT` at its end, `CORE_REGISTER_COMPONENT` in `reflect.cpp`. That gives editor, scene files, `schema`, saved games.
- New command: one line in the table in `app/commands.cpp`; answer through `r(...)`, a returned value is lost. Its help text also is the list of the known parameters.
- New `.cpp` files under `engine/` are found by the build.
- Raise `kModelVersion` (cook.cpp) or `kBuiltinVersion` (assets.cpp) when the format or a built in model changes.
- Fully bindless, one root signature: b0 = 32 numbers, b1 = FrameConstants. StructuredBuffer strides equal the HLSL struct.
- Keep the number of `traceClosest`/`traceShadow` calls per shader small, big inlined ray tracing shaders have hung the graphics card.
- Never put an array into a push constant struct: HLSL starts it at a multiple of 16 bytes and takes 16 for every element. Use uint4.
- A `//` comment inside a line that goes on swallows the rest.
- `CoreEditor.exe <project> --headless` + `ctl --pid N` tests the editor. `CorePlayer.exe <project> --shot a.png --frames 120 [--scene S] [--log F]` plays a game without a window, also a finished one.
- The user interface can be operated from outside too: `ui x=49 y=18 click=left`, `shot a.png window=true`. Menus and lists use the functions in `editor/widgets.cpp` (`beginMenu menuItem beginCombo option listRow checkbox`), not the ones of ImGui.
- Plants (many loose leaves or blades, found by `findSheets` in cook.cpp) get levels of detail with fewer but larger leaves, down to about 32 triangles. Rays use a level two steps coarser (`rayLod`). Plants of one model that sway in the wind share a few moving copies per level (`makeCopies` in scene.cpp), refitted every fourth frame.
- A cut (`game::cut()`, or a camera that moves more than 4 m + 3 times its last step in one frame) throws the history away. What is learned over time starts with a plain average: never let one noisy first sample stand.
- Radiance cache: cells far from the last update are relit over and over even when nothing sees them (`relight`), keep their light for a while when the hash is full, and forget the first dark samples faster. `stats` answers `lightCache` (cells in use) and `lightCacheFull` (inserts that found no room: must stay 0). It is emptied when a scene has finished loading.
- Radiance cache: besides the light every cell remembers the average colour of its surface (`cacheColor`). Blurred rays take both from there and do not run the material shader, the most expensive part of a hit. Sharp reflections and refractions run it.
- `traceAny` = any hit, opaque or not, in one traversal: for fog and everything that needs no colour. `RAYMASK_FINE` = grass and other small plants: the sun and the lamps see them, fog and scattered light do not. Cut-outs whose needles are smaller than a pixel are drawn by chance, as dense as the picture is there (raster.hlsl), and the upscaler makes them smooth.
- Rays carry a mask (`RAYMASK_*` in shared.h): scattered light passes through clear water and panes, `RAYMASK_SELECTED` finds the selection for the outline of the editor (passes/outline.hlsl).
- Editor keys: right mouse + WASD flies, F frames, W/E/R move, turn, scale, Q select, X local or world, G grid, Ctrl+P play, Ctrl+S/Z/Y/D/C/V/A, F2 rename.
- `core.cmd package` takes what the start scene, the code and `include` name, also names put together in code (`"steps/" + ground + "_%d.wav"`). It answers the size by kind and `notIncluded`: files under `assets/` that nothing names. Textures and models are stored compressed, sounds as FLAC; the packed forms stay in `.core/cache/small`, so the second build takes a third of the time. DLSS and FSR are 111 MB of every game, `"package":{"fsr":false}` leaves one out.
- `audio` answers `playing`, the files that sound right now: good for testing steps and doors without ears. `stats` has `unevenMs`, how far pictures were shown from their even place in time.
- Work that lets somebody wait calls `App::report(title, what, part)`; it draws the bar and returns false after Cancel. `CORE_PROJECTS` (environment) moves the folder of the projects, for tests of the project window.
- What a finished game needs to know about shaders goes through `custom::package()` and the manifest. A field missing there (`shared`) made built games half as fast as the editor. `ez.exe --remote` lets `ctl` measure a finished game.

## New version

`core.cmd publish 0.3.0 "What is new"` writes the version (engine/base/base.h) and CHANGELOG.md, copies the sources to the clone of the repository (`Documents/GitHub/core`), commits and pushes. `.github/workflows/release.yml` then builds it on GitHub and makes the release: `CoreSetup.exe`, `update.zip`, `files.json` (tools/release.py). An installed editor looks for a new release at its start and every six hours, shows the update button, loads `update.zip` (7 MB; the whole setup only when DLSS, FSR, the shader compiler or D3D12 changed), keeps the files that differ, renames the old ones and starts again (app/update.cpp). A folder without `installed.json`, such as this one, is never updated. Run `core.cmd test` before.

- DLSS: `nvngx_dlss*.dll` (NVIDIA RTX SDKs licence), FSR: AMD FidelityFX (own licence of AMD, may be passed on, no reverse engineering). `licenses.txt` goes into every finished game.
