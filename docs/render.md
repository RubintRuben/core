# Light, materials, effects, quality

## Light

All light is physical and, unless the player chooses otherwise, ray traced: every lamp, glowing material and the sky casts shadows, bounces and shows in reflections. There is nothing to bake: bounced light is worked out by itself and kept, see below. `Environment`: `sunElevation` sets the time of day (below 0 = night), `sunAzimuth`, `sunIntensity`, `haze`, `fogDensity`, `skyMap` (HDR panorama instead of the sky). `Light`: Point, Spot, Rect; candle 12 lm, bulb 800, ceiling lamp 3000, floodlight 30000; larger `radius` = softer shadows. Glowing materials: `emissive` colour × `emissiveStrength` nits (screen 300, neon 5000, bulb 100000). Boxes, tubes, panes and balls that glow all over in one colour light the room without any noise, like a `Light`; other shapes and glowing textures are a little less calm.
The sun has its own ray for every pixel: a blade of grass, a leaf or a crumb of plaster throws its exact shadow, sharp where it touches the ground and softer the further away, and nothing of it is filtered that is wider than the real penumbra. `Foliage.shadows` is therefore on by default, grass too.
Exposure adapts by itself; `PostProcess.localExposure` (0..1, .3) lifts dark rooms and holds back bright windows in one picture, like the eye; `PostProcess.exposureCompensation` in stops, `autoExposure=false manualEv=12` for a fixed look (sun 15, dusk 10, room 7, night 0).

`render lighting=Fast` takes shadow maps for the sun and the lamps (`shadowQuality` Low Medium High) instead of rays, and one sharp ray for a reflection. The light of the surroundings is the same as with rays, so both look nearly alike; small glowing things count as round lamps, and only the four most important lamps have shadow maps, the others send one ray per pixel (hard edges). In the editor both are in the menu for the quality of the picture at the top right, under "Shadows and lighting". It is meant for cards that are slow at rays: on an RTX card only small scenes get faster. (The engine needs a card with ray tracing in any case: RTX 20, RX 6000, Arc or newer.)
Bounced light is worked out once and kept at the surfaces of the level, so it stands still while the camera moves. What changes is learned again by itself: a door, a wall that disappears, a lamp that is switched off within about a second, up to four lamps that move or flicker in every picture, the sun as it wanders. Things that move get their light from the air around them. The first time a level is opened its light is worked out for some seconds before it is shown, afterwards it comes from `.core/light`, where it is kept whenever the level is left.
The first time a scene is opened its picture appears after some 5 to 10 seconds, and the light behind it is finished within a minute or two in an editor that is left alone, also that of a big house. While you work or play it only gets the time that is left over, and takes longer. Until then it is softer and settles slowly. It is kept in `.core/light` (some 10 to 60 MB for a scene), also when the scene is only opened from a running game, and `package` puts it into the game: open every scene once in the editor and wait before you build a game, or the game works it out at each start (`package` warns). Delete the file to start over.
`render lighting=Live` works out all bounced light anew in every picture, as before 0.7: slower and less calm, for worlds that never stand still. Only there `rays` counts: `Adaptive` (default) gathers it with probes on the screen, `Half` and `Full` trace a path for every other or every pixel.
Walls keep light out when they are closed: boards with gaps of a few millimetres let the sun through and flicker, because the gaps are thinner than a pixel. Put a thin board behind them.

## Weather and night

```core
set Environment Environment={clouds:.9,rain:1,wetness:1,wind:2.4,windDirection:40}
```
`clouds` 0..1 (they shade the sun), `rain` 0..1 draws rain, splashes and puddles, never below a roof; `wetness` stays after the rain. `wind` moves everything that uses the wind functions of `custom.hlsl`, `core:foliage` too. Below the horizon the sun becomes the moon if you give it a small `sunIntensity` (.045); stars come by themselves. Raise `PostProcess.minEv` (4.4) so that night stays dark. Leaves: `translucency=.7` lets light through.

## Materials

`mat assets/x.mat key=value ...` creates or changes. Look at `schema Material`. Metal: `metallic=1`, the colour is the reflection. Glass: `transmission=1 ior=1.5 roughness=0`, coloured by `attenuation` per metre. Car paint: `clearcoat=1`. Leaves: `alphaMode=Mask doubleSided=true`. Dirty panes, foil, holograms: `alphaMode=Blend`, the fourth number of `baseColor` is how much of it is there (`baseColor=.2,.2,.2,.3`); without a texture they are perfectly smooth, but of several behind each other only the nearest is seen. `ormTexture`: R occlusion, G roughness, B metallic. A folder of textures from a texture site: baseTexture, normalTexture, ormTexture (roughness alone also works). `uvScale=[4,4]` repeats.

## Own shaders

Any of three functions, parameters as `//!` lines: type name default range hint. The types: float float2 float3 float4 color int texture normalmap datamap. A mistake is reported with file and line in the `warnings`, the surface turns purple; the correction is taken over while running.

```hlsl
//! color tint 0.1,0.5,1 colour of the stripes
//! float speed 1 0..10 metres per second
//! float bend 0.1 0..2
//! texture dirt
void surface(inout Surface s, Params p, SurfaceInput i) { // after the standard material: s.baseColor roughness metallic emissive(kilo-nits) normal transmission
    float w = frac(i.position.y * 4 - i.time * p.speed); s.baseColor = lerp(s.baseColor, p.tint, step(.5, w)) * tex(p.dirt, i.uv, i).rgb; s.emissive = p.tint * (w > .95 ? 4 : 0);
}
void vertex(inout Vertex v, Params p) { v.position.x += sin(v.worldPosition.y * 3 + v.time) * p.bend; } // object space, every frame; shadows and reflections follow
float alpha(float a, Params p, SurfaceInput i) { return a * step(.1, noise(i.uv * 20)); } // makes it a cut-out
```
```core
mat assets/stripes.mat shader=core:hologram params={tint:[1,.2,.1],lines:40}
add Ghost position=0,1,0 MeshRenderer={model:"core:human",materials:["assets/stripes.mat"]}
asset.info core:water
```
Helpers in `shaders/include/custom.hlsl`: `tex texTop texTriplanar unpackNormal tangentToWorld noise fbm voronoi hash1`. Real depth out of a height map, for walls and grounds near the camera: `float2 uv = i.uv + reliefUv(p.orm, 2, metres, depth, i)` (channel, metres per repeat, depth in metres), `reliefTop(...)` for grounds in metres of xz, `reliefShade(...)` with `sunDirection()` for the small shadows in it. Library: `core:water` (on `core:grid200`, with `transmission=1 ior=1.33 attenuation=.35,.1,.06`), `core:hologram`, `core:dissolve` (`amount` 0..1), `core:foliage` (wind), `core:terrain`. `asset.info core:water` lists the parameters. `vertex` costs an update of the ray tracing data per object and frame: fine for dozens of objects, not for thousands. `//! shared` lets copies of one model share the movement.
`i.primary` is false when a ray looks at the surface (sharp reflections, things under water). Leave out normal maps, fine noise and extra texture layers there: `if (!i.primary) { ... return; }`. That halved the cost of the light at a brook.
From code: `MaterialDesc d = materialDesc("assets/x.mat"); d.params.set("amount", t); buildMaterial("fade", d)` and use `mem:fade`.

## Particles, decals, fog, camera

```core
add Fire position=0,0,0 ParticleEmitter={rate:300,life:[.5,1.2],speed:[1,2.5],size:[.15,.4],sizeEnd:.2,color:[1,.55,.15],colorEnd:[1,.08,.01],emissive:12,additive:.8,gravity:-.15,turbulence:1.5,spread:12}
add Smoke position=0,1,0 ParticleEmitter={rate:25,life:[3,5],speed:[.6,1],size:[.3,.5],sizeEnd:5,color:[.12,.12,.12],opacity:.35,drag:.6,turbulence:.6}
add Sparks position=2,1,0 ParticleEmitter={playing:false,life:[.4,1.5],speed:[3,8],size:[.01,.02],stretch:.03,color:[1,.6,.2],emissive:100,additive:1,gravity:1,collide:true,spread:180,lit:false}
emit Sparks 200
add Puddle position=0,0,2 scale=2,.5,2 Decal={color:[.1,.1,.1],opacity:.6,roughness:.03}
set Environment Environment={fogDensity:.01,volumetric:true} PostProcess={aperture:1.4,focusDistance:5,motionBlur:.5}
add Mist position=0,1,-5 scale=12,3,12 FogVolume={density:.15}
```
A body or helmet camera: `PostProcess={lensDistortion:.8,lensRim:.6,lensBlur:.6,videoNoise:.6,chromaticAberration:.3}` (each 0..1): bent wide picture, round dark edge of the lens that ends in orange, blurred corners, noise of a small sensor. More of the kind: `rollingShutter` (the picture leans and wobbles while the camera turns or shakes), `videoCompression` (blocks and soft colours, more while it moves), `videoSharpness` (bright and dark lines along edges), `lensDirt` (smears that catch light), `lensDrops` (rain on the glass; let the game lower it under a roof). `audio().microphone(.85f)` makes the sound fit. Use it with a wide `Camera.fov` (90 and more).
`p->emit(200)` from code. Particles are simulated on the graphics card, a million is possible; big transparent ones close to the camera are what costs. They are lit by all lamps with shadows (`lit`), are not visible in reflections. A `Decal` projects along its local -Y through the box given by the scale: blood, dirt, puddles, bullet holes.

## Quality and upscaling

`render quality=3` (0 native, 1 quality, 2 balanced, 3 performance, 4 ultra performance), `upscaler=0` DLSS, 1 own TAA, 2 none, 3 FSR; without an RTX card the engine changes to FSR 4 or the TAA by itself. `denoiser=0` automatic, 1 DLSS Ray Reconstruction (best picture, slower), 2 own. `save=true` writes it to project.json. In pictures below 1.3 million pixels (the view of the editor) 2, 3 and 4 use one step more, half of a small window is too little. `referenceMode=true` is a path tracer without tricks, for comparing.
Measured at 1080p Performance: own TAA 187 fps, FSR 3.1 173, DLSS 142 with the best picture in motion.
A finished game measures itself at its first start and switches to `lighting=Fast` or a lower resolution when the card cannot do 60 pictures per second; not again after the player has chosen something.
Players change it in `ui::settingsMenu` or `game::setOption("render", Json::object().set("quality", 2))`; `textures` 512, 1024, 2048 or 0 limits the size of textures.
