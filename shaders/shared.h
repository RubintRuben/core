// Structures shared between C++ and HLSL. Keep float4 members on 16 byte offsets.
// Units: metres, radiance in kilo-nits (kcd/m^2), illuminance in kilo-lux.
#ifndef CORE_SHARED_H
#define CORE_SHARED_H
#ifdef __cplusplus
#include "base/math.h"
namespace core::gpu {
using uint = u32; struct uint2 { u32 x, y; }; struct uint4 { u32 x, y, z, w; }; struct int4 { i32 x, y, z, w; }; using float4x4 = mat4;
#define ROW_MAJOR
#else
#define ROW_MAJOR row_major
#endif

#define INST_VISIBLE 1u        // rasterised (camera visible)
#define INST_SKINNED 2u        // animated vertices: meshlet bounds are not valid
#define INST_SELECTED 4u
#define INST_FORCE_ALPHA 8u    // material override needs alpha testing although the mesh is opaque
#define INST_MOVED 16u
#define INST_PANE 64u            // flat glass or water
#define INST_HELD 256u           // moves right in front of the camera: a weapon, a hand. It gets the light of the air around the camera, and blurred light does not see it
#define INST_LIVE 512u           // has moved just now or is animated: takes its light from the air around it, and the light that is kept on walls does not know it
#define INST_BULB 128u           // all of that is small: lighting = Fast takes it for a round lamp
#define INST_LIGHT 32u           // its emissive geometry is in the light list and sampled directly

#define MAT_ALPHA_MASK 1u
#define MAT_ALPHA_BLEND 2u     // stochastic transparency, resolved by the temporal upscaler
#define MAT_DOUBLE_SIDED 4u
#define MAT_TRANSMISSIVE 8u
#define MAT_NONOPAQUE (MAT_ALPHA_MASK | MAT_ALPHA_BLEND | MAT_TRANSMISSIVE)
#define MAT_UNLIT 16u
#define MAT_CUSTOM_ALPHA 32u    // the project shader decides about the opacity
#define MAT_CLEAR 128u         // transmits nearly everything
#define MAT_VEIL 256u          // blended and everywhere equally opaque: laid over the finished picture like panes of glass, without any dots
#define MAT_CUSTOM_VERTEX 64u   // the project shader moves vertices
#define customId(flags) (((flags) >> 16) & 0x7FFFu) // project shader of a material, 0 = none

#define LIGHT_SPHERE 0u
#define LIGHT_SPOT 1u
#define LIGHT_RECT 2u
#define LIGHT_MESH 3u          // emissive geometry: extra = instance, dx = geometry index inside the mesh, dy dz cosOuter = mean intensity, cosInner = 1: a small one
#define SHAPE_BALL 1u          // it shines like a ball, like a box, or like a pane that is bright on one side (the one that cross(a, b) points to); 0: nobody knows, its triangles have to be asked one by one
#define SHAPE_BOX 2u
#define SHAPE_PANE 3u

#define RAYMASK_ALL 7u
#define RAYMASK_SELECTED 8u    // outline of the editor
#define RAYMASK_SHADOW 2u
#define RAYMASK_SCATTER 4u     // for blurred light, which goes straight through clear water and panes
#define RAYMASK_VISIBLE 1u
#define RAYMASK_STILL 32u      // for light that is kept: only what stands still
#define RAYMASK_FINE 16u       // grass and other small plants: their shadows count where one sees them, not for fog and the light that goes round

#define NO_INDEX 0xFFFFFFFFu
#define MESHLET_CHUNK 64
#define MAX_VISIBLE_MESHLETS (1u << 20)
#define MASKED_BASE (2u << 18)          // masked bucket: the second half of the visible list, a forest is full of cut-outs
#define GLASS_BASE ((1u << 20) - (1u << 16)) // water and glass, when they are drawn on their own
#define MAX_CHUNKS (1u << 18)

struct Instance {              // 128 bytes
    float4 world[3];
    float4 prevWorld[3];
    uint mesh, materialTable, flags, entity;
    float maxScale; uint rayMask; uint pad0, pad1;
};
struct Mesh {                  // one per LOD (or per skinned instance), 64 bytes
    float4 sphere;             // object space bounds
    uint buffer, meshletOffset, meshletCount, geometryOffset;
    uint meshletVertexOffset, meshletTriangleOffset; uint blasLo, blasHi;
    uint geometryCount, rayGeometryOffset, shadowMesh, pad2; // shadowMesh: a coarser level for shadow maps, NO_INDEX = this one; rays may see a coarser level of plants
};
struct Geometry {              // one per submesh, 48 bytes
    uint vertexBuffer, positionOffset, attribOffset, prevPositionOffset; // prevPositionOffset: NO_INDEX when static
    uint indexBuffer, indexOffset, submesh, material;
    uint triangleCount, loose, pad2, pad3; // loose: leaves and blades, hundreds of small sheets that point everywhere
};
struct Meshlet {               // 32 bytes
    float4 sphere;
    uint cone;                 // snorm8 axis.xyz, cutoff
    uint vertexOffset, triangleOffset;
    uint counts;               // vertices | triangles << 8 | geometry << 16
};
struct VertexAttrib {          // 16 bytes
    uint normal;               // octahedral snorm16x2
    uint tangent;              // octahedral snorm16x2, sign in the lowest bit
    float u, v;
};
struct Material {              // 112 bytes
    float4 baseColor;
    float emissiveR, emissiveG, emissiveB, alphaCutoff;
    float metallic, roughness, normalScale, transmission;
    float ior, clearcoat, clearcoatRoughness, lodOffset; // lodOffset = 0.5 * log2(w * h) of the main texture
    uint texBase, texNormal, texOrm, texEmissive;
    float uvScaleX, uvScaleY, uvOffsetX, uvOffsetY;
    uint flags; float attenuationR, attenuationG, attenuationB; // Beer-Lambert absorption per metre
};
struct Light {                 // 96 bytes
    float px, py, pz; uint type;
    float cr, cg, cb; float radius;      // colour = intensity in kcd (rect: radiance * area)
    float dx, dy, dz; float range;       // spot and rect direction
    float cosInner, cosOuter; float power; uint extra; // rect: half width/height packed in extra as half2
    float ax, ay, az; uint shape; float bx, by, bz, thick; // glowing geometry whose light is known exactly, see SHAPE_BOX: two half edges of the box, half its size along the third
};
#define EMIT_RESET 1u
#define EMIT_COLLIDE 2u
#define EMIT_DIE_ON_HIT 4u
#define EMIT_LIT 8u
#define EMIT_FOLLOW 16u
#define EMIT_PREWARM 32u
struct Emitter {               // 272 bytes, see the ParticleEmitter component
    float4 rotation, position, prevPosition; // w: scale, time step
    float4 shapeSize;          // w = spread in radians
    float4 color0, color1, color2; // start, middle, end
    float4 wind;               // w = gravity in m/s^2
    float4 lifeSpeed, sizes;   // min and max of both; size min, max, factor at the end, stretch
    float4 spin, forces;       // rotation and spin ranges; drag, turbulence, its scale, softness
    float4 surface, fade;      // bounce, friction, emission, additive; fade in, fade out, frame rate
    uint first, capacity, spawnStart, spawnCount;
    uint texture, columns, rows, flags;
    uint shape, seed; float midpoint; uint pad;
};
#ifdef __cplusplus
struct Particle { float x, y, z, age, vx, vy, vz, life, r, g, b, sun; uint seed; float rotation, size; uint pad; };
#else
struct Particle { float3 position; float age; float3 velocity; float life; float3 ambient; float sun; uint seed; float rotation, size; uint pad; };
#endif
#define DECAL_WORDS 8
#define DECAL_MAX (DECAL_WORDS * 32)
struct Decal { float4 toLocal[3]; float4 bounds, color, surface, fade; uint texBase, texNormal, texOrm, pad; }; // surface: roughness, metallic (negative = keep), emission, colour on; fade: cosine limit, 1 / edge
struct ShadowView { ROW_MAJOR float4x4 clip; float4 rect, info, origin; }; // rect: scale and place in the atlas; info: metres per texel, metres of depth, smallest radius in texels, 1 / width. origin.x: nothing further towards the light is in this map, .y: where its depth begins. Lamps: texel per depth, 0, near plane, used; origin: position and range
struct FogBox { float4 toLocal[3]; float4 color, shape, wind; }; // color.w = density; shape: ball, softness, noise, noise scale; wind.w = emission
struct FrameConstants {
    ROW_MAJOR float4x4 view;
    ROW_MAJOR float4x4 worldToClip;        // jittered
    ROW_MAJOR float4x4 worldToClipNoJitter;
    ROW_MAJOR float4x4 prevWorldToClipNoJitter;
    ROW_MAJOR float4x4 prevWorldToClip;    // jittered, matches last frame's HZB
    ROW_MAJOR float4x4 prevView;
    float4 cameraPos;                      // w = near plane
    float4 prevCameraPos;                  // w = time in seconds
    float4 rayCorner, rayDx, rayDy;        // primary ray for uv: corner + uv.x * dx + uv.y * dy (view depth 1), unjittered
    float4 frustum[4];                     // world space planes, inward normals (left, right, bottom, top)
    float renderW, renderH, invRenderW, invRenderH;
    float displayW, displayH, jitterX, jitterY;
    float4 sunDirection;                   // towards the sun, w = cos of the angular radius
    float4 sunColor;                       // illuminance at ground level, w = angular radius
    uint frameIndex, instanceCount, lightCount, flags;
    float exposure, mipBias, pixelSpread, skyIntensity;  // pixelSpread = radians per pixel
    uint instances, meshes, geometries, materials;
    uint materialTable, lights, tlas, lightCdf;
    uint skyView, transmittance, envMap, hzb;
    uint hzbW, hzbH, hzbMips, historyValid;
    float envIntensity, envRotation, fogDensity, fogHeightFalloff;
    float4 fogColor;                       // w = fog start distance
    uint cacheKeys, cacheAccum, cacheRadiance, cacheSize;
    float cacheCell, deltaTime; uint meshLightCount; float prevExposure;
    float4 groundColor;                    // seen below the horizon
    float2 prevJitter; uint materialParams; uint decalCount;
    uint decals, decalTiles, fogVolume, fogBoxes; // fogVolume: integrated light and transmittance along the view rays, NO_INDEX = plain fog
    float fogRange, fogAnisotropy; uint fogBoxCount, cacheColors;
    uint shadowViews, shadowMap, skySh, cloudMap; // NO_INDEX where not in use
    float4 weather;                        // rain, wetness, clouds, share of the sun that gets through them
    float4 wind;                           // direction (x, z), strength, how far it has blown, in metres
    uint shifted, airLight, lastIndex, shiftedPad; // lastIndex: frameIndex of the picture before, numbers in between belong to the rounds of Renderer::learn. airLight: what is seen from the camera in all directions, `air` in passes/gather.hlsl. shifted: how far the surface of every pixel has moved through the world since the last picture
    uint4 lampShadows;                     // lights with a shadow map
    float4 lightHold, lightStale, lightMoved; // spheres: a lamp may just be flashing (the light cache waits), a lamp has changed for good (the light cache learns anew)
    uint lightEpoch, relit; float lightSpeed; uint shapedLights; // counts the changes, 1 to 255; relit: one has just happened; how fast the lamps, doors and other large things in lightMoved move or turn, 0 to 1; shapedLights: glowing meshes that are not round bulbs
    uint stored, liveFade; float liveShare; uint storedPad2; uint4 liveLamps; // light that is kept (include/pieces.hlsl), and the lamps that are no part of it
    uint cachePlaces, albumOf, album, cacheBeacons; // where the cells of the radiance cache are, for passes/tend.hlsl; the album: include/album.hlsl
    uint albumLight, albumPad0, albumPad1, albumPad2;
};
#define FRAME_FLAG_REFERENCE 1u
#define TEND_MOST 24576u       // cells of the radiance cache that get a ray of their own per frame, passes/tend.hlsl
#define TEND_FOUND 24          // places in its buffer, after the arguments of the indirect dispatch
#define TEND_NEED 16
#define TEND_LAST_NEED 20
#define TEND_USUAL 28          // the need of the last seconds
#define TEND_BUDGET 32
#define TEND_WANTED 48         // pages that were missing or old in this frame, their usual number, and how many may be made
#define TEND_WANTED_USUAL 52
#define TEND_PAGES 56
#define TEND_FETCH 36          // arguments of another one: cells whose page of the album is missing or old
#define ALBUM 49152u           // pages of the album
#define ALBUM_FETCH 256u       // of them, looked at anew per frame at most
struct AlbumPage { float x, y, z; uint normal, owner, stamp; float exposure; uint count; };
#define FRAME_FLAG_SKY_ENVMAP 2u
#define FRAME_FLAG_NO_CACHE 4u
#define FRAME_FLAG_WHITE_NOISE 16u        // independent samples in time, required by DLSS Ray Reconstruction
#define FRAME_FLAG_FAST 32u               // shadow maps instead of rays for the sun and the lamps
#define FRAME_FLAG_PANES 64u              // with rays: flat glass and water are drawn over the finished picture
#define FRAME_FLAG_WHITE 8u                // lighting only view: white materials

#ifdef __cplusplus
static_assert(sizeof(Instance) == 128 && sizeof(Mesh) == 64 && sizeof(Geometry) == 48 && sizeof(Meshlet) == 32 && sizeof(Material) == 112 && sizeof(Light) == 96 && sizeof(Emitter) == 272 && sizeof(Particle) == 64);
} // namespace core::gpu
#endif
#endif
