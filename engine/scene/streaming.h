// Core Engine - parts of a level that load and unload while playing (SubScene), and the differences between a scene file and its present state (saved games, parts that were changed).
#pragma once
#include "scene/components.h"

namespace core {
namespace scenes { // on lists of entities as in a scene file; from any thread
    CORE_API Json canonical(const Json& entities);                 // written the way World::save writes it
    CORE_API Json diff(const Json& before, const Json& after);     // both canonical
    CORE_API Json patch(const Json& before, const Json& change);   // before: canonical
    CORE_API Json read(string_view path, i32 slot = -1);           // the entities of a scene file; slot >= 0: with the numbers of a SubScene
}
class CORE_API Streaming : NoCopy {
public:
    Streaming(); ~Streaming();
    void update(World& w, float3 viewer, bool playing, bool wait = false); // once per frame, uses about a millisecond; wait: until everything in reach is there
    bool busy() const; f32 progress() const; u32 loaded() const; f32 ms() const; // reading or filling parts; time on the main thread in this frame
    void wait(); // for the background work, before the game module or the project goes away
    // saved games: `collect` answers quickly, `finish` compares with the files on a background thread
    struct State { vector<std::tuple<u32, string, Json>> loaded; vector<std::pair<u32, std::shared_ptr<struct PartChange>>> away; }; State collect(World& w); static Json finish(State s);
    void restore(Json parts); // for the World::load that comes next
private:
    struct Impl; std::unique_ptr<Impl> m;
};
} // namespace core
