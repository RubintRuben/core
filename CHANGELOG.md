# Changes

## 0.7.1

- Starting a level again (after dying, for example) no longer freezes: the longest picture takes 76 ms, and its light stays
- Big levels open faster: the finished pieces of a terrain are kept on disk
- A shader that is edited while the engine runs: what the picture shows is compiled first and changes long before the last one is done
- No bright squares in what polished shelves and other shiny things mirror
- Rain: thinner, finer streaks
- Leaves, edges and other fine things cost less: threads on the graphics card no longer wait for each other while they look up bounced light
- Body cameras: `PostProcess.rollingShutter`, `videoCompression`, `videoSharpness`, `lensDirt`, `lensDrops`, and `audio().microphone()` for the sound that goes with it
- `Skeleton` moves the bones of a model by code, `game::bones` tells where they are at rest
- Characters walk over mounds, roots and stones at an even pace: uphill as fast as on the level, no jump at the crest, and nothing loose below their feet throws them any more. Steps no longer make them faster at high frame rates
- The lens of `PostProcess`: a soft round edge that ends in orange (`lensRim`), a stronger blur towards it (`lensBlur`)
- `CharacterController.velocity` is the way that was really travelled: nobody runs on the spot in front of a wall any more, and steps on stairs do not make it jump

## 0.7.0

- Faster: outside in a big house scene 90 instead of 56 pictures a second, inside 117 instead of 107 (RTX 2060 SUPER, DLSS Balanced, 1166x678). While light is still being learned it only takes the time that is left, so a new level no longer stutters
- Games with many monsters, shots and loot run twice as fast: 105 instead of 50 pictures a second in the same battle with 250 monsters. Everything that appeared, flashed or stopped for a moment used to count as a change of the level, and its light was worked out again without a pause
- `updateTexture` pictures (`mem:name`) work on sprites as well: maps, darkness, drawing in 2D games
- Light of a big house is finished after about a minute in the editor instead of four
- No single spots of light on far walls that vanish when one comes closer
- Playing together: `net::host`, `net::join`, `net::send`, `net::messages`, see `docs/code.md`
- Compiled shaders that nobody has used for two weeks are thrown away by themselves. After much work on shaders they had grown to a gigabyte
- Bounced light is built anew: it is worked out once, kept at the surfaces of the level and only learned again where something changes. Walls, corridors and shadows stand still while the camera walks and turns, at any distance. In a big house the whole picture takes 6.6 instead of 11.4 ms
- The editor saves that light next to the project and finished games bring it along, so a level starts with its light complete. A level that is only opened from a running game keeps its light as well: it used to be learned anew at every start, in the middle of the picture
- Starting a level with many loose things no longer makes half of its light start over, and light that is learned for the first time settles softly instead of jumping in patches
- No points of daylight in the corners of dark rooms, where two walls and the ceiling touch
- A room whose lamp goes out is black after about two seconds, also in a big level that is still being learned
- A room whose last window or door is closed gets really dark, also with white walls, and no ray of the sun stays in its fog
- Fog in rooms: no pale or yellow patches and no bright points of daylight along the walls any more
- The light of a level is always kept when it is left, also after a short walk; before that it had to be learned again at every start
- A level that is opened for the first time gets its light ahead of the player: no room lights up only when one looks into it
- A project with a 2D scene in it packs the light of its other scenes as well
- A few loose things that lie elsewhere no longer make a small level forget its light
- A lamp that moves, a torch for example, lights up its surroundings within a few frames and without a patch. When a door opens or a wall disappears, the light of the room follows within about a second
- `lighting=Fast` has the same calm bounced light. `lighting=Live` is the old way, for worlds that never stand still
- Automatic brightness is calmer: a glance at a window no longer makes the walls of a room darker and brighter
- The light of lamps and its shadows are new: exact from the first picture on, without noise. Nothing flickers any more and no patches run through the shadows while the camera turns or walks
- What a turn uncovers is lit at once, instead of clearing up over half a second
- Dark rooms with light only in the gaps of a door: no squares around the door, no blotches on it, and no outline of the last picture on the floor while turning
- Long corridors, and rooms whose light comes through a gap or a far window, are free of blotches: rays now know where the light comes from
- Walking through corridors: the light no longer changes with every step, highlights follow the camera at once, and the relief of the walls stays while moving
- The weapon and the hands no longer light up and go dark while walking
- A new scene appears with its light finished. It used to be learned while walking around, patch by patch, for several seconds
- A muzzle flash no longer leaves patches of light in the rooms and corridors behind it
- Projects with own shaders start without compiling everything again each time
- Materials with own shaders are ready before the first picture. At the first start of a project a level could stand there white for most of a minute, with light to match
- Editor: no more jerk of the picture twice a second while playing
- Touching things with very many triangles no longer costs 80 ms per frame, collision shapes keep only what can be felt
- Standing at a window costs less than half of what it did, 2.3 instead of 5.6 ms
- Sharper picture in small windows and in the view of the editor
- Screens with 120 Hz and more: pictures stay equally long where that leaves at least 60 per second
- Walls, floors and ceilings shine next to windows as they do in reality: rough surfaces at flat angles had only a quarter of their reflection
- Glass is free of grain and dots, with the built in filter and with Ray Reconstruction, and what lies behind a window stays sharp while walking
- Turning quickly: the engine remembers the light of the places around the camera, also of those behind it, and shows them finished in the first picture
- Neon tubes, ceiling panels and other glowing boxes and balls light their surroundings without noise and with exact shadows
- Editor: the menu for the quality of the picture now also switches between ray traced and fast shadows
- Going from a scene with plants to one without and back could freeze the graphics card ("The GPU device was lost"): things of the old scene stayed in its list after their memory was freed
- When another program keeps the graphics card fully busy the engine waits for its turn; after 8 seconds it used to go on and wrote over what the card was still reading
- Rooms with small windows, rooms behind other rooms and houses in the woods are much closer to the right brightness, a large part of the bounced light got lost on the way
- Closed rooms no longer keep sunlight that fell in while their walls were still loading
- Soft edges of shadows are smooth, of the sun and of lamps, and glowing things light what is right beside them
- With more than 16 lamps in sight every one of the 32 strongest is exact
- The fourth number of baseColor was lost when a material was saved or loaded: alphaMode=Blend now really lets through what it says. Panes, foil and holograms are smooth, without dots, and their shadows as well
- Curtains, paper and lampshades pass light on into the room
- Glass reflects what is outside of the picture without streaks, and what lies behind a pane stays sharp
- New command: sweep moves the camera and saves every picture, to find flicker
- RenderSettings.spatialReuse is gone, it did nothing any more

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
