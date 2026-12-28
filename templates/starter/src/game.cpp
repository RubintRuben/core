// Game code. Every .cpp file in src/ is compiled into Game.dll; the editor rebuilds and reloads it when a file changes.
#include "core.h"
using namespace core;

// A component: plain fields (shown in the inspector, saved in scenes) plus optional start / update / fixedUpdate / onCollision / stop.
struct Spinner {
    float speed = 45; // degrees per second
    void update(World& w, Entity e, float dt) {
        Transform t = w.local(e);
        t.rotation = axisAngle({0, 1, 0}, radians(speed) * dt) * t.rotation;
        w.setLocal(e, t);
    }
};
CORE_COMPONENT(Spinner, CORE_FIELD(speed, Range{-720, 720}, Tip{"degrees per second"}))
