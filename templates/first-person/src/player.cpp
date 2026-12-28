// A player seen from inside. The first child of the entity with the CharacterController is the camera.
#include "core.h"
using namespace core;

struct Door { // turns around its own origin, so put the leaf into a child
    float angle = 100, speed = 220; bool open = false; float now = 0;
    void update(World& w, Entity e, float dt) { const float to = open ? angle : 0; now += clamp(to - now, -speed * dt, speed * dt); w.setRotation(e, fromEuler({0, now, 0})); }
};
CORE_COMPONENT(Door, CORE_FIELD(angle, Range{-170, 170}, Tip{"degrees"}), CORE_FIELD(speed), CORE_FIELD(open), CORE_FIELD(now, State{}))

struct FirstPerson {
    float walkSpeed = 3, runSpeed = 6, jumpSpeed = 4.6f, sensitivity = .06f, reach = 2.4f, eyes = 1.65f;
    float yaw = 0, pitch = 0, fall = 0, stride = 0, bob = 0, rise = 0; bool menu = false;

    void start(World&, Entity) { input::lockCursor(true); }
    void update(World& w, Entity e, float dt) {
        auto* c = w.get<CharacterController>(e); if (!c || w.children(e).empty()) return; const Entity cam = w.children(e)[0];
        if (input::pressed(Key::Escape)) { menu = !menu; game::setTimeScale(menu ? 0.f : 1.f); input::lockCursor(!menu); }
        if (menu) { pause(); return; }

        // look
        const float2 m = input::mouseDelta(); const Gamepad& pad = input::gamepad();
        yaw -= m.x * sensitivity + pad.right.x * 150 * dt; pitch = clamp(pitch - m.y * sensitivity + pad.right.y * 110 * dt, -87.f, 87.f);
        const quat turn = axisAngle({0, 1, 0}, radians(yaw)), look = turn * axisAngle({1, 0, 0}, radians(pitch));

        // walk
        const float2 a = input::moveAxis(); const float3 want = rotate(turn, float3(a.x, 0, -a.y)) * (input::down("run") ? runSpeed : walkSpeed); float3 v = c->velocity;
        const float k = 1 - std::exp(-dt * (c->grounded ? 12.f : 2.f)); v.x = lerp(v.x, want.x, k); v.z = lerp(v.z, want.z, k);
        if (c->grounded) fall = input::pressed("jump") ? jumpSpeed : 0; else fall -= 9.81f * dt; v.y = fall;
        const float before = w.position(e).y; physics().moveCharacter(w, e, v, dt);

        // the eyes follow steps softly and sway a little
        if (c->grounded) rise += before - w.position(e).y; rise = clamp(rise * std::exp(-dt * 13), -.4f, .4f);
        const float speed = c->grounded ? length(float2(c->velocity.x, c->velocity.z)) : 0; stride += speed * dt * 2.1f; bob = lerp(bob, saturate(speed / walkSpeed), 1 - std::exp(-dt * 7)); const float s = std::sin(stride);
        Transform t = w.local(cam); t.rotation = look; t.position = float3(0, eyes + rise - s * s * .03f * bob, 0); w.setLocal(cam, t);

        // use what is in front of the eyes
        const float3 eye = w.position(cam), dir = rotate(look, float3(0, 0, -1)); const RayHit hit = physics().raycast(eye, dir, reach, e); Door* door = nullptr;
        for (Entity q = hit.hit ? hit.entity : Entity{}; w.valid(q) && !door; q = w.parent(q)) door = w.get<Door>(q);
        ui::circle(ui::at(.5f, .5f), 3, {1, 1, 1, door ? 1.f : .5f});
        if (door) { ui::text(ui::at(.5f, .5f, {0, 34}), door->open ? "E   Close" : "E   Open", {.size = 26, .align = ui::Align::Center}); if (input::pressed("use")) door->open = !door->open; }
    }
    void pause() {
        ui::rect({0, 0}, ui::screen(), {0, 0, 0, .55f}); if (!ui::settingsMenu(ui::at(.5f, .5f, {-450, -400}), {900, 800})) { menu = false; game::setTimeScale(1); input::lockCursor(true); }
    }
};
CORE_COMPONENT(FirstPerson, CORE_FIELD(walkSpeed), CORE_FIELD(runSpeed), CORE_FIELD(jumpSpeed), CORE_FIELD(sensitivity, Tip{"degrees per mouse count"}), CORE_FIELD(reach), CORE_FIELD(eyes, Tip{"height of the camera"}), CORE_FIELD(yaw), CORE_FIELD(pitch))
