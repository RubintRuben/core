// Core Engine - skeletal and node animation sampling.
#pragma once
#include "assets/model.h"
#include "scene/components.h"

namespace core {
struct Pose { vector<mat4> nodes; u64 frame = 0; vector<mat4> from; mat4 world; f32 left = 0, total = 0; bool limp = false; /* after a ragdoll: the pose it lay in fades into the animation */ }; // model space node matrices
CORE_API const AnimClip* findClip(const ModelData& m, string_view name); // empty name = first clip
CORE_API void evaluatePose(const ModelData& m, const Animator& a, Pose& out);
void getUp(const ModelData& m, Pose& p, f32 dt); // blends out of `from`
CORE_API void solveIk(const ModelData& m, World& w, Entity e, Pose& p, f32 dt); // IkTarget children
CORE_API void restPose(const ModelData& m, Pose& out);
void placeBones(const ModelData& m, Skeleton& s, Pose& out); // what code says, last of all
CORE_API void advanceAnimators(World& w, f32 dt); // moves the time of all animators, root motion, events
} // namespace core
