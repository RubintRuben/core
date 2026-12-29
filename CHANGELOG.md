# Changes

## 0.6.0

- No more patches of light that appear in shadows and slowly fade: bounced light stands still when nothing changes, with ray tracing and without it
- Light follows what happens: a room gets dark when its door closes, and nothing stays on the wall behind a torch, a moved lamp or a rolling ball
- Reflections on metal keep up with the camera and are free of noise
- Without ray tracing rooms are now lit by the same bounced light as with it
- Sound of rooms is new: rays find out how a corridor, a hall or a forest answers, and every sound rings accordingly, also the player's own shots and steps (audio().playHere)
- What a surface soaks up is guessed from the name of its material; Collider.absorb and AudioSource.echo set it exactly
- Traced sound works when the camera is inside the player's own body
- Echoes follow the volume of their bus

## 0.5.0

- Shadows of the sun are exact: every blade of grass, leaf and stone throws its own, sharp where it touches the ground and softer further away. Nothing slides or trails behind while you walk, with ray tracing and without it
- Bounced light no longer leaves blotches in dark rooms, in fog or after arriving at a new place
- PostProcess.localExposure: dark rooms and bright windows in one picture, like the eye sees them
- Own shaders: real depth out of a height map (relief, reliefTop, reliefUv, reliefShade), for bricks, planks and forest floors
- Glowing models light their surroundings like lamps
- Characters that start slowly climb stairs, and teleporting one by moving its entity works
- Raycasts tell which material of a model was hit
- The gamepad only steers the game whose window is in front
- The window of a build keeps its size
- Lighting without ray tracing is faster in forests, and the shadows of high branches are as soft as with it
- Volumetric fog costs less
- Scenes with many own shaders load faster: the shaders are built once instead of several times

## 0.4.0

- Light: no more blotches with ray tracing and no more dancing dots without it. Leaves and grass keep their light while they move, fog no longer shows patches after a turn, and reflections are calmer
- Fog follows the exposure at once: it stayed too bright for seconds after stepping out of a house
- Lighting without ray tracing knows the sky above every place: closed rooms are dark, and light comes in through the window
- Forests: far plants are made of fewer, larger leaves, everything hidden is left out, and thousands of plants move in the wind. A dense forest runs at about 100 frames per second in 1080p on an RTX 2060 SUPER
- Editor: an overview of the project when nothing is selected, a calmer and clearer look
- Camera effects for body and helmet cameras: lensDistortion, lensRim, lensBlur, videoNoise in PostProcess
- Opening scenes again and again no longer fills the memory: every time the whole terrain stayed behind
- Files in the cache of a project that nobody has needed for a month are removed
- Pictures in include of project.json are also there for loadImage in a finished game

## 0.3.1

- The editor and games with v-sync no longer hold back pictures: an empty scene ran at 49 instead of 144 fps on a 144 Hz screen
- Open folder, Import and Browse no longer freeze the editor
- The editor goes on drawing while a window for choosing files is open

## 0.3.0

- Scale tool: a box with handles. A side moves alone and the opposite side stays where it is, a corner keeps the proportions. Alt scales from the middle, Shift the whole thing, Ctrl in steps
- Project window: smaller, with pictures, search, rename, copy, delete (to the recycle bin) and templates: starter, first person, 2D platformer, empty
- Building shows what it is doing, can be cancelled, and takes a few seconds from the second time on. The result tells what takes the space. Finished games are about half as big: compressed textures, models and sounds, and only the libraries the game uses
- Finished games contain everything they need, also sounds and pictures whose names are put together in the code
- Loading a project shows its progress, and a finished game starts faster
- Even movement with v-sync on screens with 100 Hz and more: every picture stays equally long
- No more black patches on tree trunks, no sunlit fog inside closed rooms, far less flicker in dark places
- Ray traced light uses its rays where they are needed (rays=Adaptive): 10 to 15 percent less work for the graphics card, and fog costs a third less
- Colliders follow doors and lifts that code or animations move
- Editor: group, align, drop to the ground, nudge with the arrow keys, hide and show, Shift + move makes a copy, all keys with F1, and unsaved work comes back after a crash
- Saved settings of players keep only what they chose, so that new versions can bring better defaults

## 0.2.1

- Updates are smaller: a new C++ runtime no longer loads the whole setup

## 0.2.0

- Lighting without ray tracing (`lighting=Fast`): shadow maps, ambient occlusion and reflections from the picture, about twice as fast. Players choose it in the settings, and a finished game picks what suits the graphics card at its first start
- Ray traced light needs half of the rays, a quarter faster
- Finished games run as fast as in the editor: the wind in the trees was computed for every single tree
- Weather: clouds, rain, puddles, wind. Night with stars
- Settings for players with pages for graphics, sound and controls, every key can be changed. Full screen with F11 or Alt+Enter
- Every key of the keyboard, typing, text fields
- "Build game" also makes a zip to send, and starting the wrong file explains itself
- Setup program, new logo, and updates with one click
