// Core Engine - audio: wav, mp3, flac and ogg. Positioned sounds are traced with rays: walls muffle them, sound bends around corners and through doors, walls echo, rooms reverberate.
#pragma once
#include "scene/components.h"

namespace core {
class CORE_API Audio : NoCopy {
public:
    Audio(); ~Audio();
    void start(World& w); void stop(); void update(World& w, float3 listener, quat rotation, f32 dt = 1 / 60.f); // mirrors AudioSource components
    // Paths may contain * for a random one of several files: "assets/step*.wav". Buses are made by using their name; music, voice and sfx exist
    void play(string_view path, f32 volume = 1, f32 pitch = 1, string_view bus = "sfx"); // fire and forget, not positioned
    void playHere(string_view path, f32 volume = 1, f32 pitch = 1, string_view bus = "sfx", f32 room = 1); // made by the listener: the own gun, steps, breath. Close to both ears, and the room answers
    void stopSound(string_view path); // fades out whatever plays this file
    void playAt(string_view path, float3 position, f32 volume = 1, f32 pitch = 1, f32 maxDistance = 50, string_view bus = "sfx");
    void music(string_view path, f32 fadeSeconds = 1, f32 volume = 1);                // loops, cross fades from the music before; an empty path fades out
    void setPlaying(Entity e, bool on); bool playing(Entity e) const; void setMasterVolume(f32 v); bool available() const;
    void setVolume(string_view bus, f32 volume, f32 seconds = .1f); void muffle(string_view bus, f32 amount, f32 seconds = .1f); // 0 = clear, 1 = like through a door
    void duck(string_view bus, string_view by, f32 amount);                            // bus gets quieter while the other one plays; music under voice by 0.5 from the start
    void microphone(f32 amount);                                                       // 0..1: everything sounds as the small microphone of a body or action camera records it. Off again when the game stops
    vector<string> buses() const; vector<string> playing() const; /* files that sound right now */ f32 level(string_view bus) const;                                                  // how loud it is right now, 0..1: for lips and lights
    void setTraced(bool on); bool traced() const;                                      // off: only direction and distance, for all sounds
    struct Room { f32 seconds = 0, level = 0, size = 0, open = 1; int voices = 0, traced = 0; f32 ms = 0, load = 0; /* share of one processor core that mixing takes, measured only headless */ }; Room room() const; // what the rays found around the listener
    void mix(f32 dt); void record(); bool saveRecording(string_view path, f32& seconds, f32& peak); // headless: records what the player would hear
private:
    struct Impl; std::unique_ptr<Impl> m; vector<Entity> m_wanted;
};
CORE_API Audio& audio();
} // namespace core
