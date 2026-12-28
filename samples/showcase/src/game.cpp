// The showcase game: walk around in first person, throw balls at the crates, switch the lamps.
#include "core.h"
using namespace core;

struct Ball { // knocks when it hits something hard enough, disappears after a while
    float life = 12, quiet = 0;
    void update(World& w, Entity e, float dt) { quiet -= dt; if ((life -= dt) <= 0) w.destroy(e); }
    void onCollision(World& w, Entity e, Entity other, const Collision& c) { if (c.impulse > 0.4f && quiet <= 0) { quiet = 0.1f; audio().playAt("assets/sounds/knock.wav", c.point, min(c.impulse * 0.05f, 0.6f), 1.5f); } }
};
CORE_COMPONENT(Ball, CORE_FIELD(life))

struct Crate {
    float quiet = 0.5f;
    void update(World& w, Entity e, float dt) { quiet -= dt; }
    void onCollision(World& w, Entity e, Entity other, const Collision& c) { if (c.impulse > 4 && quiet <= 0) { quiet = 0.15f; audio().playAt("assets/sounds/knock.wav", c.point, min(c.impulse * 0.01f, 0.8f), 0.7f); } }
};
CORE_COMPONENT(Crate)

struct Swing { // lanterns move a little in the draught
    float amplitude = 2, period = 3.4f;
    void update(World& w, Entity e, float dt) { Transform t = w.local(e); float p = w.stableId(e) * 1.7f; t.rotation = fromEuler({amplitude * std::sin(game::time() * 6.283f / period + p), 0, amplitude * 0.6f * std::sin(game::time() * 5.1f / period + p * 2)}); w.setLocal(e, t); }
};
CORE_COMPONENT(Swing, CORE_FIELD(amplitude, Range{0, 30}, Tip{"degrees"}), CORE_FIELD(period, Range{0.5f, 10}, Tip{"seconds"}))

struct FirstPerson { // on an entity with a CharacterController; the first child is the camera at eye height
    float walkSpeed = 3.2f, runSpeed = 6, jumpSpeed = 4.6f, sensitivity = 0.05f, throwSpeed = 16;
    float yaw = 0, pitch = 0, step = 0, bob = 0, hint = 8;

    void start(World& w, Entity e) { yaw = degrees(std::atan2(-forward(w.rotation(e)).x, -forward(w.rotation(e)).z)); w.setRotation(e, {}); /* only the camera turns */ input::lockCursor(true); }
    static float3 forward(quat q) { return rotate(q, {0, 0, -1}); }

    void update(World& w, Entity e, float dt) {
        auto* c = w.get<CharacterController>(e); if (!c || w.children(e).empty()) return; Entity cam = w.children(e)[0];
        if (input::pressed(Key::Escape)) input::lockCursor(!input::cursorLocked()); if (!input::cursorLocked() && input::pressed(Key::MouseLeft)) { input::lockCursor(true); return; }
        if (input::cursorLocked()) { float2 m = input::mouseDelta(); yaw -= m.x * sensitivity; pitch = clamp(pitch - m.y * sensitivity, -85.f, 85.f); }
        const Gamepad& pad = input::gamepad(); yaw -= pad.right.x * 150 * dt; pitch = clamp(pitch + pad.right.y * 110 * dt, -85.f, 85.f);
        quat look = axisAngle({0, 1, 0}, radians(yaw)); float2 axis = input::moveAxis(); bool run = input::down(Key::Shift) || input::down(PadButton::LeftStick);
        float3 want = rotate(look, float3(axis.x, 0, -axis.y)) * (run ? runSpeed : walkSpeed), v = c->velocity; float k = 1 - std::exp(-dt * (c->grounded ? 12.f : 2.f)); v.x = lerp(v.x, want.x, k); v.z = lerp(v.z, want.z, k);
        if (c->grounded) { v.y = 0; if (input::pressed(Key::Space) || input::pressed(PadButton::A)) v.y = jumpSpeed; } else v.y -= 9.81f * dt;
        physics().moveCharacter(w, e, v, dt);

        float speed = length(float2(c->velocity.x, c->velocity.z)); if (c->grounded && speed > 0.5f) { float before = step; step += speed * dt / 0.75f; bob = lerp(bob, 1.f, 1 - std::exp(-dt * 8)); if (int(before) != int(step)) audio().play("assets/sounds/step.wav", 0.10f + speed * 0.02f, 0.9f + 0.2f * float(int(step * 7) % 10) / 10); } else bob = lerp(bob, 0.f, 1 - std::exp(-dt * 8));
        Transform t = w.local(cam); t.position = {0, 1.65f + std::sin(step * 6.283f) * 0.018f * bob, 0}; t.rotation = look * axisAngle({1, 0, 0}, radians(pitch)); w.setLocal(cam, t);
        if (input::cursorLocked() && (input::pressed(Key::MouseLeft) || input::pressed(PadButton::RightShoulder))) throwBall(w, w.position(cam), forward(w.rotation(cam)));
        if (input::pressed(Key('F'))) w.each<Light>([&](Entity l, Light& x) { x.enabled = !x.enabled; w.touch(l); });
        if (input::pressed(Key('R'))) game::restart();
        hud(dt);
    }
    void throwBall(World& w, float3 from, float3 dir) {
        static const char* look[] = {"assets/materials/ball_red.mat", "assets/materials/ball_blue.mat", "assets/materials/chrome.mat", "assets/materials/gold.mat"}; static int n = 0;
        Entity b = game::spawn(w, "core:sphere", from + dir * 0.5f); w.setScale(b, float3(0.24f)); w.get<MeshRenderer>(b)->materials = {AssetRef(look[n++ % 4])}; w.touch(b);
        w.add<Collider>(b); w.add<RigidBody>(b, {.mass = 1.2f, .restitution = 0.45f, .ccd = true}); w.add<Ball>(b); physics().setVelocity(b, dir * throwSpeed); audio().play("assets/sounds/throw.wav", 0.25f);
    }
    void hud(float dt) {
        float2 c = ui::screen() * 0.5f; ui::circle(c, 3, {1, 1, 1, 0.85f}); ui::circle(c, 9, {1, 1, 1, 0.25f}, 1.5f); hint -= dt;
        if (hint > 0) ui::text(ui::at(0.5f, 1, {0, -70}), "WASD  move     Shift  run     Space  jump     Left click  throw     F  lamps     R  restart     Esc  cursor", {.color = {1, 1, 1, saturate(hint)}, .size = 24, .align = ui::Align::Center});
    }
};
CORE_COMPONENT(FirstPerson, CORE_FIELD(walkSpeed), CORE_FIELD(runSpeed), CORE_FIELD(jumpSpeed), CORE_FIELD(sensitivity, Tip{"degrees per mouse count"}), CORE_FIELD(throwSpeed))
