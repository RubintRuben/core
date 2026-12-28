# Terrain, plants, big levels, saved games, memory

```core
scene.new
terrain assets/land.terrain style=hills size=800 samples=1025 height=60 seed=4
sculpt flatten [0,0] radius=30
sculpt raise [[60,-80],[120,-60]] radius=15 strength=8
paint 2 [[0,0],[40,-20],[90,-30]] radius=3
ground [[0,0],[60,-80]]
add Grass parent=land Foliage={models:["core:grass"],density:4,radius:50,shadows:false}
add Trees parent=land Foliage={models:["core:tree","core:tree2","core:pine"],density:.01,radius:600,cluster:.6,trunk:.25}
add Rocks parent=land Foliage={models:["core:rock","core:rock3"],density:.01,radius:300,scale:[.5,2.5],sink:.2}
add Sea position=0,-2,0 scale=2000,1,2000 MeshRenderer={model:"core:grid200",materials:["assets/sea.mat"]}
mat assets/sea.mat shader=core:water transmission=1 ior=1.33 roughness=.03 attenuation=.35,.1,.06
cam above=3 position=0,0,20 target=40,8,-60
shot shots/land.png
```

- Styles: mountains hills dunes islands canyon flat, or `heightmap=assets/h.png`. `sculpt raise|set|flatten|smooth|noise`, `paint 0 grass 1 rock 2 earth 3 snow`. `ground` tells the height, `cam above=` keeps over it. Digging works while playing too: `terrain::sculpt(*terrain::get(path), "raise", x, z, 3, -1)`; it is gone after `stop`, kept in saved games. Physics, path finding and plants follow at once.
- Without a material the ground is `core:terrain`: rock on slopes, snow and beach by height; make a `.mat` with that shader to give it textures: `mat assets/ground.mat shader=core:terrain params={grass:"assets/grass.png",snowHeight:80}` and `set land Terrain.material=assets/ground.mat`. An own shader gets the painted layers with `//! datamap splat`.
- Foliage stays off painted roads, `layer` puts it only on one layer, any model works.

## Levels of any size

`SubScene={scene:"scenes/house.scene",distance:80,size:[20,8,20]}` puts another scene file here; it loads in the background when the camera comes close and remembers what happened in it when it leaves. Without `distance` it is always there. Up to thousands of entities per part load without hitches. Edit a part in its own file. What shall survive a part gets no parent there. `game::loadScene` changes everything at once.

## Saved games

`game::saveGame("slot", data)` / `game::loadGame("slot")` keep the whole state: positions, all registered fields, created and destroyed entities, dug ground, loaded parts, velocities. Nothing to write by hand except: register the fields that matter, and check `w.restored` in `start()` before creating things. Files are in Documents/My Games/<project>. Commands: `game.save a`, `game.load a`, `game.saves`.

## Memory

Models and textures load in the background and are shared. Those that nothing uses leave the graphics card when it gets full, and textures get smaller before memory runs out. `asset.trim` does the first now; `asset.limit textures=1024 vramMB=6000` shows how it looks on a smaller card. `stats` shows both sizes.
