# Game code

Every `.cpp` in `src/` goes into `Game.dll`. The editor rebuilds and reloads it when a file changes, also while playing. `core.cmd code <project>` prints only errors. The signatures are in the headers below `engine/`: `scene/world.h` `app/game.h` `physics/physics.h` `nav/nav.h` `audio/audio.h` `ui/ui.h` `platform/platform.h` (input) `scene/terrain.h` `assets/builder.h` `assets/video.h`, `base/math.h`.

Order in a frame: fixedUpdate (60 Hz) → path finding → physics → animation → update → cutscenes → sound → picture. `start` runs before the first update, also for entities created later. Do not keep pointers from `w.get<T>()` over frames, keep the `Entity` and test `w.valid(e)`. After changing a field of an engine component that is mirrored elsewhere (MeshRenderer, Light, RigidBody, Collider, Tilemap) call `w.touch(e)`; position, rotation, Animator, Vehicle, NavAgent, ParticleEmitter, Sprite do not need it.

## First person player

```cpp
struct Player {
    float speed = 4, mouse = .12f, yaw = 0, pitch = 0;
    void start(World& w, Entity e) { input::bind("jump", "Space PadA"); input::lockCursor(true); }
    void update(World& w, Entity e, float dt) {
        auto* c = w.get<CharacterController>(e); if (!c) return;
        yaw -= input::mouseDelta().x * mouse; pitch = clamp(pitch - input::mouseDelta().y * mouse, -89.f, 89.f); w.setRotation(e, fromEuler({0, yaw, 0}));
        for (Entity k : w.children(e)) if (w.has<Camera>(k)) { Transform t = w.local(k); t.rotation = fromEuler({pitch, 0, 0}); w.setLocal(k, t); }
        const float2 m = input::moveAxis(); float3 v = rotate(w.rotation(e), float3(m.x, 0, -m.y)) * speed; // -Z is forward
        v.y = c->grounded ? (input::pressed("jump") ? 5.f : 0.f) : c->velocity.y - 9.81f * dt;
        physics().moveCharacter(w, e, v, dt);
        if (input::pressed(Key::MouseLeft)) if (RayHit h = physics().raycast(w.position(e) + float3(0, 1.6f, 0), rotate(w.rotation(e) * fromEuler({pitch, 0, 0}), float3(0, 0, -1)), 100, e)) {
            w.send(h.entity, "hit"); audio().playAt("assets/snd/shot*.wav", h.point); physics().addImpulseAt(h.entity, normalize(h.point - w.position(e)) * 20.f, h.point); }
    }
};
CORE_COMPONENT(Player, CORE_FIELD(speed), CORE_FIELD(mouse), CORE_FIELD(yaw), CORE_FIELD(pitch))
```

## Playing together

One game is the host, the others join it (`net::`, TCP, port 7777 unless you say otherwise). Whatever is sent reaches everybody else, in order and without loss.

```cpp
struct Online {
    hash_map<u32, Entity> others; float wait = 0;
    void update(World& w, Entity e, float dt) { // e = the own player
        if (!net::connected() && input::pressed("host")) net::host(); // friends type net::address(), the address of this computer
        if (!net::connected() && input::pressed("join")) net::join("192.168.1.5");
        for (const net::Message& m : net::messages()) { // what has come since the last frame: read it in update, not in fixedUpdate
            if (m.name == "pos") { Entity& o = others[m.from]; if (!o) o = game::spawn(w, "assets/player.prefab", m.data["p"].f3()); w.setPosition(o, m.data["p"].f3()); w.setRotation(o, fromEuler({0, m.data["yaw"].f(), 0})); }
            if (m.name == "net.left") { w.destroy(others[m.from]); others.erase(m.from); } // also "net.joined" (I am in), "net.came" (another one), "net.lost" (no connection, data = why)
        }
        if ((wait -= dt) < 0) { wait = .05f; net::send("pos", Json::object().set("p", w.position(e)).set("yaw", 0)); } // 20 times a second is plenty, go over to it smoothly
    }
};
```
`net::hosting()` decides who moves the monsters and counts the points: only the host, the others are told. `net::send(name, data, player)` goes to one of them, 0 is the host. Data that comes from others can be anything: check it. Over the internet the router of the host has to let the port through, and Windows asks once whether it may.

## Spawning, events, menu, saving

```cpp
struct Match {
    int score = 0; bool menu = false;
    void start(World& w, Entity) { if (!w.restored) game::spawn(w, "core:sphere", {0, 5, 0}); } // restored: a saved game brings its entities along
    void onEvent(World&, Entity, const string& s) { if (s == "point") score++; }
    void update(World& w, Entity e, float dt) {
        ui::text(ui::at(1, 0, {-30, 20}), format("%s %d", game::tr("score").c_str(), score), {.size = 40, .align = ui::Align::Right}); // the view is always 1080 units high
        if (input::pressed(Key::Escape)) { menu = !menu; game::setTimeScale(menu ? 0.f : 1.f); input::lockCursor(!menu); }
        if (!menu) return; const float2 p = ui::at(.5f, .3f, {-200, 0});
        if (ui::button("Save", p, {400, 60})) game::saveGame("slot1", Json::object().set("score", score));
        if (ui::button("Load", p + float2(0, 80), {400, 60})) game::loadGame("slot1");
        if (!ui::settingsMenu(p + float2(460, 0), {600, 700})) menu = false; // resolution, quality, volumes, keys
        if (ui::button("Quit", p + float2(0, 160), {400, 60})) game::quit();
    }
};
CORE_COMPONENT(Match, CORE_FIELD(score))
```

- Create: `Entity e = w.create("Name", parent); w.add<MeshRenderer>(e).model.path = "core:cube"; w.touch(e); w.setPosition(e, p);`, or `game::spawn(w, "assets/x.prefab", p)`. Remove: `w.destroy(e)` (at the end of the update, safe in loops).
- All with a component: `w.each<Enemy, NavAgent>([&](Entity e, Enemy& x, NavAgent& a) { ... });`
- Calls between components: `w.send(e, "event")` → `onEvent`; or `w.get<Other>(e)->f()` with the struct in a header in `src/`: `CORE_DECLARE_COMPONENT(Door)` below it there, `CORE_REGISTER_COMPONENT(Door, CORE_FIELD(...))` in one `.cpp`; code that uses `w.get<Door>` or `w.each<Door>` stands below the first line. `Range`, `State`, `World` ... belong to the engine, choose other names.
- Engine events: `timeline.end`, `nav.arrived`, `part.loaded`, `part.unloaded`, `<clip>.end` of sprites, everything in `Animator.events`.
- `onCollision(World&, Entity self, Entity other, const Collision& c)`: point, normal, impulse. Sensors report too.
- Input: `input::down/pressed/released/value` with an action name, `Key` or `PadButton`; actions come from `input` in project.json or `input::bind`. `input::listen()` returns the key just pressed, for a menu that changes keys: `game::setOption("input", ...)`.
- Keys: every name works in actions and in `input::key("NumpadEnter")`: letters, digits, F1..F24, Space Enter Tab Escape Backspace, arrows, Shift LeftShift RightShift (Ctrl, Alt the same), CapsLock, Numpad0..9 NumpadAdd .., Comma Period Minus .., Oem102, LeftWin Menu, MouseLeft/Right/Middle Mouse4/5, WheelUp/Down, PadA .. PadRY. `keyName(k)` is the way back, `repeated(k)` like typing.
- Actions called `forward back left right` drive `input::moveAxis()`, so that players can change them in the settings.
- Typing: `ui::field("Name", p, {400, 50}, text, 20)`; while `ui::writing()` leave the keys of the game alone. `input::typed()` is the raw text of this frame. `ui::tabs`, `ui::slider(..., step, shown)`.
- F11 and Alt+Enter switch to full screen in every game and are remembered.
- Meshes, textures and materials at run time: `MeshBuilder`, `buildTexture`, `buildMaterial` return a `mem:` path for `MeshRenderer`.
- `updateTexture("ripples", 256, 256, texels)` every frame for pictures that change (water, maps): 16 bit floats, read with a `datamap` parameter set to `mem:ripples`. With 32 bit texels (red in the lowest byte) it is a picture in colour, for a screen in the game or a `Sprite` with `texture="mem:ripples"` (a map, darkness). `loadImage("assets/ui/map.png", image, error)` reads the pixels of a file; name such files in `include` of project.json, otherwise a finished game has them only compressed.
- Logging: `CORE_INFO`, `CORE_WARN`, `CORE_ERROR` (printf style). Warnings show up in the next command answer: the cheapest way to debug.
- Heavy work: `jobs::parallelFor(count, batch, [&](u32 i) { ... })`, `jobs::background([...] { ... })`; only the main thread may change the World.
- `game::option/setOption` keeps choices of the player, `game::save/load(name, Json)` small files of your own, `game::tr(key)` translates with `lang/<language>.json`.
- `game::shake(1)`, `game::cut()` after moving the camera to another place, `game::setTimeScale(.3f)` slow motion, `game::loadScene("scenes/b.scene")`, `game::cameraRay(ui::mouse(), o, d)`.
