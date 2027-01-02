# Sound

`AudioSource={clip:"assets/snd/x.wav",loop:true}` in the world, or from code `audio().playAt("assets/snd/step*.wav", p)`, `audio().playHere(...)` for what the player does (own gun, steps, breath: no direction, but the room answers), `audio().play(...)` without a place or a room (menus), `audio().music("assets/snd/theme.ogg", 2)` with a cross fade. `*` picks one of several files.

Ray traced (default): walls muffle, sound comes around corners and through doors, far bangs arrive late. 128 rays with 16 reflections each find out how the place around the ears answers, and a convolution plays it: a corridor flutters, a hall rings for seconds, a forest hardly answers. It follows doors and walls that move. How much a surface soaks up is guessed from the names of its material, model and entity (tile, concrete, wood, curtain, moss ...); `Collider.absorb` says it exactly (.02 tiles, .12 wood, .6 carpet). `AudioSource.echo` (0..2) for recordings that contain their room already; the last argument of `playHere` does the same. Record or cut sounds dry: the engine adds the room. `audio().room()` tells seconds, level, size and `open` (0 closed, 1 no walls): a shot outside can mix in a recording of its roll by that. The volume of the bus `echo` is the amount of all echoes.
`traced=false` on a source or `audio().setTraced(false)` for all: only direction and distance. `ReverbZone` replaces what the rays found by a fixed reverb in a box. `AudioListener` puts the ears somewhere else than the camera.

Buses are made by their name: sfx, music, voice exist. `setVolume(bus, v, seconds)`, `muffle(bus, 1)` like behind a door or under water, `duck("music", "voice", .5)`; the volumes of the player are in `ui::settingsMenu`.

`audio().microphone(0..1)`: everything sounds as the small microphone of a body or action camera records it: no deep bass, dull treble, a level that it sets by itself. A shot drives it into its limit, then the rest is quiet for a moment.

Checking without ears: `audio.record`, wait, `audio.record path=shots/a.wav` writes what the player hears; `audio play=x.wav here=true` plays like `playHere`; `audio` tells sounds, levels and what the rays found about the room.

```core
audio music=assets/snd/theme.wav seconds=.5 optional=true
audio bus=music volume=.4
audio
```
