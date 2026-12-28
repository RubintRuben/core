# Changes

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
