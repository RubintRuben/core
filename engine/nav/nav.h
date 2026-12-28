// Core Engine - path finding and crowds. Nothing to bake: where one can walk is found with rays in 8 m tiles, in the background, when somebody needs it.
// Give an entity a NavAgent and set `target` or call go(point). With a CharacterController it moves through physics, without one it glides over the ground (much cheaper, thousands are fine).
#pragma once
#include "scene/components.h"

namespace core {
struct NavPath { vector<float3> points; vector<u32> jumps; /* from these points on to the next one over a NavLink */ f32 length = 0, ms = 0; u32 visited = 0; bool complete = false; /* false: leads as close as possible */ };
class CORE_API Nav : NoCopy {
public:
    Nav(); ~Nav();
    void start(World& w); void stop(); void update(World& w, f32 dt); // moves every NavAgent, once per physics step
    NavPath find(float3 from, float3 to, f32 radius = .35f, f32 height = 1.8f); // waits for the result; from any thread
    bool nearest(float3 p, float3& out, f32 range = 3, f32 radius = .35f);      // closest place where one can stand
    bool random(float3 around, f32 range, float3& out, f32 radius = .35f);      // some place that can be reached from there, to wander or flee
    bool walkable(float3 a, float3 b, f32 radius = .35f);                       // in a straight line without obstacles
    void invalidate(const AABB& box); // static and kinematic bodies, tiles and terrain do this by themselves
    struct Stats { u32 tiles = 0, agents = 0, flows = 0, searches = 0; f32 ms = 0, tileMs = 0; }; Stats stats() const;
private:
    struct Impl; std::unique_ptr<Impl> m;
};
CORE_API Nav& nav();
} // namespace core
