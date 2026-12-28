// A small platformer. x right, y up, one unit is one tile.
#include "core.h"
using namespace core;

struct Runner {
    float speed = 7, jump = 11.5f; int coins = 0; float late = 0, early = 0; float3 home;
    void start(World& w, Entity e) { if (!w.restored) home = w.position(e); }
    void update(World& w, Entity e, float dt) {
        float3 v = physics().velocity(e), p = w.position(e); v.x = lerp(v.x, input::moveAxis().x * speed, 1 - std::exp(-dt * 14)); bool ground = false; for (float x : {-.35f, 0.f, .35f}) ground |= physics().raycast(p + float3(x, 0, 0), {0, -1, 0}, .68f, e).hit;
        late = ground ? .1f : late - dt; early = input::pressed("jump") ? .12f : early - dt; // a jump counts shortly after the edge and shortly before the ground
        if (late > 0 && early > 0) { v.y = jump; late = early = 0; } if (input::released("jump") && v.y > 0) v.y *= .5f; if (v.y < 0) v.y -= 12 * dt; physics().setVelocity(e, v);
        if (Sprite* s = w.get<Sprite>(e)) if (const float x = input::moveAxis().x; x != 0) s->flipX = x < 0; if (p.y < -14) { w.setPosition(e, home); physics().setVelocity(e, {}); }
        ui::text({40, 36}, format("Coins  %d", coins), {.size = 36});
    }
};
CORE_COMPONENT(Runner, CORE_FIELD(speed), CORE_FIELD(jump), CORE_FIELD(coins, State{}), CORE_FIELD(home, State{}))

struct Coin {
    float t = 0; float3 at;
    void start(World& w, Entity e) { at = w.position(e); t = at.x; }
    void update(World& w, Entity e, float dt) {
        t += dt; w.setPosition(e, at + float3(0, std::sin(t * 3) * .1f, 0));
        w.each<Runner>([&](Entity h, Runner& r) { if (length(w.position(h) - w.position(e)) < .8f) { r.coins++; w.destroy(e); } });
    }
};
CORE_COMPONENT(Coin, CORE_FIELD(at, State{}))
