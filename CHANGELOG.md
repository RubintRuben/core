# Changes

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
