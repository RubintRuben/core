// Core Engine - cutscenes. A Timeline moves anything in the scene along keys: { "Camera.position": [[0, 0,2,5], [3, 4,2,5]], "Lamp.Light.intensity": [[1, 0], [1.2, 900, "linear"]], "Door.event": [[2, "open"]] }
//   track     "<entity>.<what>": position, rotation (degrees or an entity), scale, visible, lookAt (point or entity), at (place, rotation and field of view of an entity), event, or Component.field. "self" is the entity with the Timeline
//             or one of: camera (entity that becomes the picture), sound [time, file, volume?], music [time, file, fade seconds?], video [time, file, volume?] on the whole picture until it ends, text [time, seconds, "words"], fade (0..1 black), bars (0..1), timeScale, shake [time, strength, seconds]
//   key       [time, value..., easing?]; easing says how the value gets there: smooth curve through all keys (default), "linear", "in", "out", "inout", "cut" (jumps when the key is reached)
#pragma once
#include "scene/components.h"

namespace core {
class CORE_API Timelines : NoCopy {
public:
    Timelines(); ~Timelines(); void clear();
    void update(World& w, f32 dt, f32 realDt); // moves everything and draws the text, once per frame after the game code
    bool cinematic() const;                    // one that is marked so is running
    bool takeCut();                            // the picture jumped to another place
private:
    struct Impl; std::unique_ptr<Impl> m;
};
} // namespace core
