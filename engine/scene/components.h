// Core Engine - built-in components.
#pragma once
#include "scene/world.h"

namespace core {
struct MeshRenderer { AssetRef model; i32 part = -1; /* -1 = whole model */ vector<AssetRef> materials; /* overrides by submesh order */ bool castShadows = true, visibleInReflections = true; };
struct Light { i32 type = 0; /* Point, Spot, Rect */ float3 color{1, 1, 1}; f32 intensity = 1500; /* lumens */ f32 range = 25, radius = 0.05f; f32 innerAngle = 25, outerAngle = 35; float2 size{1, 1}; bool enabled = true; };
struct Camera { f32 fov = 60, nearPlane = 0.05f; bool active = true; };
struct RigidBody { i32 motion = 2; /* Static, Kinematic, Dynamic */ f32 mass = 0; /* 0 = from volume */ f32 friction = 0.6f, restitution = 0.1f, linearDamping = 0.05f, angularDamping = 0.05f, gravityScale = 1; bool ccd = false, sensor = false, lockRotation = false, plane2D = false; };
struct Collider { i32 shape = 0; /* Auto, Box, Sphere, Capsule, ConvexHull, Mesh */ float3 size{1, 1, 1}; float3 center; i32 layer = 0, collidesWith = -1; /* bit mask of layers */ f32 absorb = -1; /* sound; -1 = the name of the material tells */ };
struct Joint { // ties this rigid body to another one, or to the world
    i32 type = 0; /* Fixed, Point, Hinge, Slider, Distance, Cone */ Entity target; float3 anchor, targetAnchor, axis{0, 1, 0}; float2 limits; f32 spring = 0, damping = .5f; i32 motor = 0; /* Off, Speed, Position */ f32 motorTarget = 0, motorForce = 1000, friction = 0, breakForce = 0; bool collide = false;
    bool broken = false; f32 value = 0; // read only: value = angle in degrees or metres along the axis
};
struct Vehicle { // on a RigidBody; its child entities with a Wheel carry it. Front is -Z
    f32 throttle = 0, steer = 0, brake = 0, handbrake = 0; /* set by the game: -1..1, -1..1 (right), 0..1, 0..1 */ i32 type = 0; /* Car, Motorcycle */ f32 torque = 500, maxRpm = 6500, antiRoll = 1500, centerOfMass = -.3f; bool autoReverse = true;
    f32 speed = 0, rpm = 0; i32 gear = 0; // read only: speed in m/s, forward is positive
};
struct Wheel { f32 radius = .35f, width = .25f, travel = .3f, stiffness = 1.6f, damping = .6f, steer = 0, drive = 1, brake = 1500, handbrake = 0, grip = 1; bool grounded = false; f32 slip = 0; }; // stiffness in Hz, steer in degrees, drive = share of the engine
struct Ragdoll { bool active = false; f32 mass = 75, friction = 4, getUp = .8f; }; // when `active` goes off the entity stands on the ground below its hips
struct Water { f32 density = 1, drag = .6f, angularDrag = .1f; float3 flow; }; // bodies float in the box given by the Transform scale, its top is the surface
struct CharacterController { f32 height = 1.8f, radius = 0.3f, maxSlope = 50, stepHeight = 0.35f; float3 velocity; bool grounded = false; f32 water = 0; /* metres under water */ };
struct Animator { // set `clip` to change the animation, it cross fades over blendTime. "Idle@0; Walk@1.6; Run@5" blends by `value`
    string clip; f32 speed = 1, time = 0; bool loop = true, playing = true; f32 blendTime = 0.2f, value = 0; bool rootMotion = false;
    string layer, layerBone; bool layerLoop = false, additive = false; f32 layerSpeed = 1, layerWeight = 1; /* a second animation on this bone and everything below it, e.g. reloading while running */ Json events = Json::object(); // {"Walk": [[0.2, "step"], [0.7, "step"]]} calls onEvent(World&, Entity, const string&) of the components
    float3 rootVelocity; bool layerFinished = false; // read only
    string layerCurrent; f32 layerTime = 0, layerBlend = 0; // internal
    bool finished = false; // read only: a clip without loop reached its end
    string current, previous; f32 previousTime = 0, blend = 1; bool started = false; // internal
};
struct Bone { string name; float3 position, rotation; }; // the entity follows this bone of its parent: weapons, hats
struct Skeleton { // the bones of this entity's model moved by code, after clips and IK. Places are in the space of the entity; a bone that is not named follows its parent
    struct Place { string bone; float3 position; quat rotation; float3 scale{1, 1, 1}; i32 node = -1; /* internal */ }; vector<Place> bones; bool active = true;
};
struct IkTarget { // child of a character: the bone reaches for this entity, or looks at it
    string bone; i32 mode = 0; /* Reach, LookAt, Foot */ f32 weight = 1; bool matchRotation = false; float3 forward{0, 0, 1}, pole; f32 maxAngle = 75; f32 offset = 0; // internal
};
struct AudioSource { AssetRef clip; f32 volume = 1, pitch = 1, minDistance = 1, maxDistance = 50; bool loop = false, playOnStart = true, spatial = true, traced = true; string bus = "sfx"; f32 vary = 0, echo = 1; };
struct NavAgent { // walks to `target` or `destination` around everything in the way; see nav/nav.h
    Entity target; float3 destination; bool moving = false; f32 speed = 3.5f, acceleration = 14, turn = 540, radius = .35f, height = 1.8f, stop = .5f, avoid = 1;
    bool arrived = false, stuck = false; float3 velocity; f32 distance = 0; // read only: stuck = there is no way, it goes as close as possible
    void go(float3 p) { destination = p; moving = true; arrived = false; target = {}; } void halt() { moving = false; target = {}; }
};
struct Navigation { f32 cell = .25f, step = .35f, slope = 50; }; // one per scene, only when other values are needed
struct NavArea { f32 cost = 3; }; // a box (Transform scale) that is avoided; 0 = cannot be entered
struct NavLink { Entity target; f32 cost = 0; bool both = true; }; // jump, ladder or gap from here to the target; 0 = from the distance
struct SubScene { // another scene file as a part of this one, at this Transform; it comes and goes while playing and remembers what happened in it
    AssetRef scene; f32 distance = 0; /* metres from the camera to the box, 0 = always */ float3 size; bool load = true, keep = true; bool loaded = false; i32 entities = 0; // the last two are read only; events part.loaded and part.unloaded
};
struct Timeline { // a cutscene, see scene/timeline.h for the tracks
    Json tracks = Json::object(); bool playing = false, loop = false, cinematic = false, skippable = true; f32 time = 0, speed = 1, length = 0; bool finished = false, skip = false; // cinematic: game::inCutscene() is true and Escape, Enter or B skip it
    void play() { time = 0; playing = true; finished = false; }
};
struct AudioListener { bool active = true; }; // hears instead of the camera, for example the head of the character
struct ReverbZone { f32 seconds = 2, level = .5f, soft = .3f; }; // a box (Transform scale) with a fixed reverb instead of the one the rays find
struct ParticleEmitter { // emits along the local +Y axis; everything is in metres, seconds and degrees
    bool playing = true; f32 rate = 50; i32 burst = 0; f32 duration = 0; bool prewarm = false; f32 timeScale = 1; i32 max = 0;
    i32 shape = 0; /* Point, Sphere, Box, Disc */ float3 shapeSize{.2f, .2f, .2f}; f32 spread = 15; bool follow = false;
    float2 life{1, 2}, speed{1, 2}, size{.1f, .2f}; f32 sizeEnd = 1, stretch = 0; float2 rotation{0, 360}, spin{-30, 30};
    float3 color{1, 1, 1}, colorMid{-1, -1, -1}, colorEnd{-1, -1, -1}; /* negative = the one before */ f32 midpoint = 0, opacity = 1, fadeIn = .1f, fadeOut = .3f, emissive = 0, additive = 0; bool lit = true;
    f32 gravity = 0, drag = .5f; float3 wind; f32 turbulence = 0, turbulenceScale = 1; bool collide = false, dieOnHit = false; f32 bounce = .3f, friction = .2f;
    AssetRef texture; float2 frames{1, 1}; f32 frameRate = 0, softness = .2f; i32 order = 0;
    float3 midColor() const { return colorMid.x < 0 ? color : colorMid; } float3 endColor() const { return colorEnd.x < 0 ? (midpoint > 0 ? midColor() : color) : colorEnd; }
    i32 pending = 0; void emit(i32 n) { pending += n; } // extra particles now, also while not playing
};
// One entity in the scene holds these. Without them the defaults apply.
struct Environment {
    f32 sunAzimuth = 40, sunElevation = 45; /* degrees */ f32 sunIntensity = 128; /* kilo-lux above the atmosphere, 0 = no sun */ float3 sunColor{1, 1, 1}; f32 sunSize = 0.53f; /* angular diameter in degrees, larger = softer shadows */
    f32 haze = 1, skyIntensity = 1; float3 groundAlbedo{0.18f, 0.17f, 0.15f};
    AssetRef skyMap; f32 skyMapIntensity = 1 /* kilo-nits per unit */, skyMapRotation = 0;
    f32 fogDensity = 0, fogHeightFalloff = 0.05f, fogStart = 0; float3 fogColor{1, 1, 1}; bool volumetric = false; f32 volumetricRange = 120, fogAnisotropy = .6f;
    f32 clouds = 0, rain = 0, wetness = 0, wind = 1, windDirection = 127;
};
struct Decal { // a picture projected along the local -Y axis; the Transform scale is the size of the box
    AssetRef texture, normalMap, ormMap; float3 color{1, 1, 1}; f32 opacity = 1, roughness = -1, metallic = -1, emissive = 0; bool normalOnly = false; f32 angleLimit = 70, edgeFade = .1f, maxDistance = 60; i32 order = 0;
};
struct Terrain { AssetRef data, material; f32 detail = 1; bool collide = true; }; // data: a .terrain file; material: any .mat, core:terrain without one. Rotation and scale of the entity are ignored
struct Foliage { // plants, stones or anything else spread over a terrain (the one it is a child of, or the first in the scene)
    vector<AssetRef> models, materials; f32 density = 1, radius = 60; float2 scale{.8f, 1.2f}, slope{0, 35}, height{-100000, 100000}; i32 layer = -1; f32 cluster = 0, clusterSize = 20, align = .3f, sink = 0; i32 seed = 1; bool avoidPaint = true, shadows = true;
    f32 trunk = 0;
};
// ---- 2D: an active Camera2D switches the whole picture to the 2D renderer. x = right, y = up, positions in units; the Transform scale and its rotation around z apply
struct Sprite {
    AssetRef texture, normalMap, material; float4 color{1, 1, 1, 1}; float2 size; f32 pixelsPerUnit = 100; float4 rect; float2 grid{1, 1}; i32 frame = 0; bool flipX = false, flipY = false; i32 order = 0; float2 pivot{.5f, .5f};
    bool smooth = true, lit = true, castShadow = false, additive = false; f32 emissive = 0; float2 parallax, repeat{1, 1};
};
struct SpriteAnimator { string clip; Json clips = Json::object(); /* {"run": "4-11@14", "idle": "0,1,2,1@6"} frames of Sprite.grid @ frames per second */ f32 speed = 1, fps = 12; bool loop = true, playing = true; f32 time = 0; bool finished = false; string current, source; vector<i32> frames; f32 rate = 0; /* internal */ };
struct Tilemap { // one character per tile, first row on top; the entity is the top left corner. Space = nothing
    vector<string> rows; Json tiles = Json::object(); /* {"#": 5} tile number of the tileset, or a colour [r, g, b, a] */ AssetRef tileset; float2 grid{1, 1}; f32 tileSize = 1; string solid; i32 order = 0; bool lit = true, castShadow = true, smooth = false; f32 friction = .6f;
    char at(i32 x, i32 y) const { return y >= 0 && y < i32(rows.size()) && x >= 0 && x < i32(rows[y].size()) ? rows[y][x] : ' '; }
    void set(i32 x, i32 y, char c) { if (x < 0 || y < 0) return; if (y >= i32(rows.size())) rows.resize(y + 1); if (x >= i32(rows[y].size())) rows[y].resize(x + 1, ' '); rows[y][x] = c; } // World::touch(entity) afterwards updates the collision
};
struct Light2D { bool enabled = true; float3 color{1, 1, 1}; f32 intensity = 1, radius = 5, angle = 360, softness = .3f, size = .15f, height = 1; bool shadows = true; f32 depth = .3f; }; // a cone points along the local +Y axis
struct Camera2D { // the position of the entity is the middle of the picture
    bool active = true; f32 size = 10; i32 pixels = 0; float3 background{.02f, .025f, .04f}, ambient{.25f, .25f, .3f}; bool gi = false; f32 giStrength = 1, bounce = .6f, bloom = .5f; bool ySort = false; Entity follow; float2 offset, deadZone; f32 smooth = 6; float4 bounds;
};
struct FogVolume { i32 shape = 0; /* Box, Sphere */ f32 density = .3f; float3 color{1, 1, 1}; f32 softness = .4f, noise = .6f, noiseScale = 1.5f; float3 wind{.2f, .05f, 0}; f32 emissive = 0; }; // local mist; the Transform scale is its size
struct PostProcess {
    bool autoExposure = true; f32 exposureCompensation = 0 /* stops */, minEv = -4, maxEv = 16, manualEv = 14, adaptationSpeed = 2, localExposure = .3f;
    i32 tonemapper = 0; /* AgX, ACES, Neutral, None */ f32 punch = 0.6f, bloom = 0.04f, vignette = 0.15f, grain = 0, chromaticAberration = 0, lensDistortion = 0, lensRim = 0, lensBlur = 0, lensDirt = 0, lensDrops = 0, videoNoise = 0, videoSharpness = 0, videoCompression = 0, rollingShutter = 0, saturation = 1, contrast = 1, temperature = 0, sharpness = 0.2f; f32 aperture = 0, focusDistance = 0, motionBlur = 0;
};
} // namespace core
CORE_DECLARE_COMPONENT(core::Environment) CORE_DECLARE_COMPONENT(core::PostProcess) CORE_DECLARE_COMPONENT(core::Sprite) CORE_DECLARE_COMPONENT(core::SpriteAnimator) CORE_DECLARE_COMPONENT(core::Tilemap) CORE_DECLARE_COMPONENT(core::Light2D) CORE_DECLARE_COMPONENT(core::Camera2D)
CORE_DECLARE_COMPONENT(core::MeshRenderer) CORE_DECLARE_COMPONENT(core::Light) CORE_DECLARE_COMPONENT(core::Camera) CORE_DECLARE_COMPONENT(core::RigidBody) CORE_DECLARE_COMPONENT(core::Collider) CORE_DECLARE_COMPONENT(core::CharacterController) CORE_DECLARE_COMPONENT(core::Animator) CORE_DECLARE_COMPONENT(core::AudioSource) CORE_DECLARE_COMPONENT(core::AudioListener) CORE_DECLARE_COMPONENT(core::SubScene) CORE_DECLARE_COMPONENT(core::Timeline) CORE_DECLARE_COMPONENT(core::NavAgent) CORE_DECLARE_COMPONENT(core::Navigation) CORE_DECLARE_COMPONENT(core::NavArea) CORE_DECLARE_COMPONENT(core::NavLink) CORE_DECLARE_COMPONENT(core::ReverbZone) CORE_DECLARE_COMPONENT(core::ParticleEmitter) CORE_DECLARE_COMPONENT(core::Decal) CORE_DECLARE_COMPONENT(core::Terrain) CORE_DECLARE_COMPONENT(core::Foliage) CORE_DECLARE_COMPONENT(core::FogVolume) CORE_DECLARE_COMPONENT(core::Joint) CORE_DECLARE_COMPONENT(core::Vehicle) CORE_DECLARE_COMPONENT(core::Wheel) CORE_DECLARE_COMPONENT(core::Ragdoll) CORE_DECLARE_COMPONENT(core::Water) CORE_DECLARE_COMPONENT(core::Bone) CORE_DECLARE_COMPONENT(core::Skeleton) CORE_DECLARE_COMPONENT(core::IkTarget)
