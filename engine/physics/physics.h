// Core Engine - rigid body physics (Jolt). Bodies mirror entities that have a RigidBody and/or Collider component.
#pragma once
#include "scene/components.h"
#include <shared_mutex>

namespace core {
struct Pose; struct ModelData;
struct RayHit { bool hit = false; Entity entity; float3 point, normal; f32 distance = 0; i32 material = -1; /* which of the materials of a MeshRenderer lies there (collider made from the model), -1: unknown */ explicit operator bool() const { return hit; } };
class CORE_API Physics : NoCopy {
public:
    Physics(); ~Physics();
    void start(World& w); void stop();                 // builds all bodies / removes them
    void step(World& w, f32 dt);                       // fixed time step
    void interpolate(World& w, f32 alpha);             // writes smooth poses between two steps into the world
    bool active() const { return m_world != nullptr; }
    RayHit raycast(float3 origin, float3 direction, f32 maxDistance = 1000, Entity ignore = {}, u32 layers = ~0u) const; // layers: bit mask. Sensors are never hit
    RayHit soundRay(float3 from, float3 to, Entity ignoreA, Entity ignoreB) const; // what the audio traces with, from any thread
    RayHit sphereCast(float3 origin, float3 direction, f32 radius, f32 maxDistance = 1000, Entity ignore = {}, u32 layers = ~0u) const;
    vector<Entity> overlapSphere(float3 center, f32 radius, u32 layers = ~0u) const; vector<Entity> overlapBox(float3 center, float3 size, quat rotation = {}, u32 layers = ~0u) const; // also finds sensors
    void explode(float3 center, f32 radius, f32 impulse, u32 layers = ~0u); // pushes everything away, less at the edge
    f32 waterDepth(float3 p) const; // metres below the surface of a Water box, 0 outside
    void addForce(Entity e, float3 f); void addImpulse(Entity e, float3 i); void addImpulseAt(Entity e, float3 i, float3 point); void addTorque(Entity e, float3 t);
    void setVelocity(Entity e, float3 v); float3 velocity(Entity e) const; void setAngularVelocity(Entity e, float3 v); float3 angularVelocity(Entity e) const;
    void teleport(Entity e, float3 position, quat rotation); // moves a body without interpolation
    void moveCharacter(World& w, Entity e, float3 velocity, f32 dt); // CharacterController: slides, climbs steps, sets `grounded` and the resulting velocity
    static void prepareShape(const string& model, bool convex); // reads and builds a collision shape ahead, from any thread
    void setGravity(float3 g); u32 bodyCount() const;
    // for the navigation, from any thread under a shared lock of navMutex(): only what does not move by itself
    struct Surface { f32 y, up; u32 body; }; void navColumn(float3 from, float3 way, vector<Surface>& out) const; bool navBlocked(float3 a, float3 b) const; AABB navBounds() const; std::shared_mutex& navMutex() const; vector<AABB> takeNavChanges();
    bool ragdollPose(Entity e, const mat4& world, const ModelData& m, Pose& p) const; std::function<bool(Entity, const ModelData*&, Pose&)> poseOf; // both sides of the skeleton; set by the engine
private:
    struct Impl; std::unique_ptr<Impl> m; World* m_world = nullptr;
};
CORE_API Physics& physics();
} // namespace core
