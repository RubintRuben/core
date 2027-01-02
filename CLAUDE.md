# Core Engine

Ray traced game engine for Windows (C++20, D3D12, HLSL 6.6). Everything can be done with text files and one command line tool; the editor is optional. This file is all you need for most work. Topics have their own files, read them only when needed:

`docs/code.md` C++ API · `docs/render.md` light, materials, own shaders, particles, decals, fog, camera effects, quality · `docs/physics.md` bodies, joints, vehicles, water, ragdoll, characters, path finding · `docs/animation.md` clips, blends, layers, IK, cutscenes, video · `docs/world.md` terrain, plants, big levels, saved games, memory · `docs/2d.md` · `docs/audio.md` · `docs/engine.md` for changing the engine itself

## Work loop

```
core.cmd new MyGame [--template first-person]   project in <user>/CoreProjects/MyGame (or give a folder); templates: starter first-person platformer-2d empty
core.cmd do MyGame file.txt [--size 1280x720]   runs a file of commands without a window; also: do MyGame "cmd; cmd"
core.cmd ctl "cmd; cmd"                    the same commands in the running editor or game
core.cmd code MyGame                       compiles src/, prints only errors
core.cmd edit|run|package MyGame           editor · play · finished game (folder with .exe and a .zip to send)
```
From Git Bash call `bin/core-cli.exe do|ctl|code|package|new ...` directly.

A command file has one command per line: `name [main argument] [second] [key=value ...]`, `#` comments. Values are JSON, quotes around simple keys and words may be left out (`{type:Spot,clip:assets/a.wav}`, not with spaces or a digit in front), `1,2,3` is an array. `Component.field=value` sets one field.

```core
# short names: shot set get ls add rm dup mat save open render cam build terrain sculpt paint ground
scene.new
add Floor position=0,-.5,0 scale=20,1,20 MeshRenderer.model=core:cube Collider={}
mat assets/red.mat baseColor=.8,.05,.02,1 roughness=.3
add Box position=0,3,0 MeshRenderer={model:"core:cube",materials:["assets/red.mat"]} RigidBody={}
add Lamp position=2,3,2 Light={intensity:3000,color:[1,.8,.6]}
set Environment Environment.sunElevation=8 PostProcess.bloom=.06
set Camera position=0,1.7,7
save scenes/test.scene
play
wait 90
get Box
shot shots/a.png
stop
```

- Commands run in order, everything is loaded before the first one. A sequence stops at the first error; `optional=true` on a command goes on.
- **Every answer lists `warnings`**: errors and warnings since the last one, unknown names with "did you mean". No warnings = nothing went wrong. Do not read the log otherwise.
- `help` = all commands. `schema Name` = all fields of a component, `Material` or `RenderSettings` with defaults, limits and hints. Ask that instead of guessing or reading headers.
- `get X` shows only what differs from the defaults, plus world position, bounds and read only state. `ls Light` finds entities by name or component.
- `play`, `wait 60` (frames, 60 = one second headless), `key W frames=30`, `mouse dx=100`, `send Door open`, `stop` test a game without anybody. `stop` restores the scene.
- `shot a.png` waits 40 frames so that the light settles, `frames=0` takes this moment. Look at pictures at 640x360 first, they are cheap. `sweep shots/a rotation=0,40,0 frames=40` moves the editor camera and saves every picture: flicker and trails only show in motion.
- `stats` gives frame rate, time per pass and memory. Compare `gpuBestMs` and the `best` values: other programs may use the graphics card.
- With the editor open, files that change on disk reload by themselves: models, textures, materials, shaders, scenes, `src/`, `project.json`.

## Conventions

Metres, seconds, kilograms, degrees. Right handed, +Y up, -Z forward, +X right. Rotation = `[pitch, yaw, roll]` degrees or a quaternion with four numbers. Light: lamps in lumens, sun in kilo-lux, `emissiveStrength` in nits, particles and shaders in kilo-nits. Colours are linear 0..1. Paths are relative to the project.

`scene.new` makes `Environment` (sun, sky, picture settings: only the first one counts) and `Camera`. While playing, the first active `Camera` counts; `cam` only moves the editor view, `set Camera ...` moves the camera of the game.

## Files

```
project.json     name, startScene, window {width,height,fullscreen,vsync}, render {RenderSettings}, input {action: "Space PadA"}, include [extra files or folders for the package], icon (a picture), package {dlss,rayReconstruction,fsr,zip: true/false}
scenes/*.scene   {"core":1,"entities":[{"id":1,"name":"Box","position":[0,1,0],"rotation":[0,45,0],"scale":[1,1,1],"components":{"MeshRenderer":{"model":"assets/a.glb"}},"children":[...]}]}
*.prefab         one entity in the same form                 prefab.save Box assets/box.prefab · spawn assets/box.prefab 0,1,0
*.mat            {"baseColor":[r,g,b,a],"roughness":.5,"metallic":0,"baseTexture":"assets/a.png",...}      schema Material
*.hlsl           own shader                                  docs/render.md
*.terrain        made by terrain.generate                    docs/world.md
<model>.import   {"scale":0.01,"up":"Z"}                     when a model has the wrong size or lies on its side
src/*.cpp        game code                                   docs/code.md
lang/<code>.json translations {"key":"text"}
```
Entity references are ids or names; a name may be used before that entity exists (not for `parent`). Write big scenes with a script (JSON) or `add` lines, not by hand; `scene.get` returns the whole scene, avoid it.

- Models: gltf glb fbx obj blend (needs Blender) usd usda usdc usdz dae stl ply 3ds abc and about 40 more. Textures: png jpg tga bmp psd hdr exr dds ktx ktx2 gif webp tif. Sound: wav mp3 flac ogg. Video: mp4 wmv mov avi, wherever a texture is accepted. `asset.info path` imports a file and tells size, parts, materials, bones, clips.
- Built in models: `core:cube sphere plane cylinder cone capsule torus quad` (1 m), `core:grid<N>`, `core:human` (1.8 m, 19 bones, 17 clips), `core:grass bush tree pine rock` (a number gives another shape: `core:tree7`).

## Components

Rendering: MeshRenderer Light Camera Environment PostProcess Decal FogVolume ParticleEmitter Terrain Foliage. Physics: RigidBody Collider CharacterController Joint Vehicle Wheel Ragdoll Water. Animation: Animator Bone Skeleton IkTarget Timeline. Sound: AudioSource AudioListener ReverbZone (rooms echo by themselves, `docs/audio.md`). World: SubScene NavAgent Navigation NavArea NavLink. 2D: Camera2D Sprite SpriteAnimator Tilemap Light2D. Plus every component in `src/`.

A visible thing that falls needs `MeshRenderer` + `RigidBody` (the collider is made from the model), a fixed one `MeshRenderer` + `Collider`.

## Game code

```cpp
#include "core.h"
using namespace core;
struct Door { // plain fields + any of start, update, fixedUpdate, onCollision, onEvent, stop
    float angle = 90, speed = 120; bool open = false; float now = 0;
    void onEvent(World&, Entity, const string& s) { if (s == "open") open = true; }
    void update(World& w, Entity e, float dt) {
        if (Entity p = w.find("Player")) if (length(w.position(p) - w.position(e)) < 2 && input::pressed("use")) open = !open;
        const float to = open ? angle : 0; now += clamp(to - now, -speed * dt, speed * dt); w.setRotation(e, fromEuler({0, now, 0}));
        if (open) ui::text(ui::at(.5f, .9f), "The door is open", {.size = 32, .align = ui::Align::Center});
    }
};
CORE_COMPONENT(Door, CORE_FIELD(angle, Range{0, 180}, Tip{"degrees"}), CORE_FIELD(speed), CORE_FIELD(open), CORE_FIELD(now, State{}))
```
Registered fields appear in the editor, in scenes and in saved games; `State{}` = read only and not in scenes. Everything is in `core.h`; see `docs/code.md`.

## What costs time (RTX 2060 SUPER, 1080p, DLSS Performance)

Bounced light is worked out once, kept in `.core/light` and packed into finished games: open each scene in the editor and leave it alone for a minute or two before `package`. Ray tracing off (`render lighting=Fast`: shadow maps, the same bounced light) is for cards that are slow at rays, on an RTX card keep the rays. City with 20 000 objects and 500 lamps 100 to 115 fps, with 100 000 objects 90, showcase 135. Of 10 ms bounced light takes 3, the shadow of the sun 1.5, DLSS 2, volumetric fog up to 1.5: nearly constant, the number of objects hardly matters. Terrain with 56 000 plants 150 fps and more at 720p. Dense forest with 29 000 plants 95 to 100, inside a ruined house with 650 objects 160. Cheap: decals 0.01 ms, 100 traced sounds 0.2 ms, 1700 particles 0.1 ms, depth of field 0.2 ms, motion blur 0.1 ms, 300 animated people below 1 ms, 3000 walking agents 2 ms.
Rules: many different lamps are fine. Repeat models instead of making new ones. Agents without a CharacterController are far cheaper. Shadows of dense grass cost about 1 ms (`Foliage.shadows=false` saves it). 2D runs at several hundred fps.

## Not there

Steam, consoles, servers that find players for each other (`net::` joins by address, `docs/code.md`). Particles and decals are missing in reflections. Of several panes of glass behind each other only the nearest is drawn. FSR 4 and AMD cards are untested.
