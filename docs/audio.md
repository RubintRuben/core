# Sound

`AudioSource={clip:"assets/snd/x.wav",loop:true}` in the world, or from code `audio().playAt("assets/snd/step*.wav", p)`, `audio().play(...)` without a place, `audio().music("assets/snd/theme.ogg", 2)` with a cross fade. `*` picks one of several files.

Ray traced (default): walls muffle, sound comes around corners and through doors, far bangs arrive late, rooms echo by their size and by `Collider.absorb` (.02 tiles, .12 wood, .6 carpet). `traced=false` on a source or `audio().setTraced(false)` for all: only direction and distance. `spatial=false` for menus. `ReverbZone` sets a fixed reverb in a box. `AudioListener` puts the ears somewhere else than the camera.

Buses are made by their name: sfx, music, voice exist. `setVolume(bus, v, seconds)`, `muffle(bus, 1)` like behind a door or under water, `duck("music", "voice", .5)`; the volumes of the player are in `ui::settingsMenu`.

Checking without ears: `audio.record`, wait, `audio.record path=shots/a.wav` writes what the player hears; `audio` tells sounds, levels and what the rays found about the room.

```core
audio music=assets/snd/theme.wav seconds=.5 optional=true
audio bus=music volume=.4
audio
```
