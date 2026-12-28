// Core Engine - decals, volumetric fog and the camera effects. Each of them costs nothing while the scene does not use it.
#pragma once
#include "render/scene.h"

namespace core {
class Effects : NoCopy {
public:
    static void registerPipelines(); ~Effects();
    void gather(World& w, const float3& eye, gpu::FrameConstants& f, const Environment& env, bool reference); // before the frame constants go to the GPU
    void decals(rhi::Cmd& c); void fog(rhi::Cmd& c, rhi::Texture& viewDepth, u32 young, bool fast); // young: pictures since the last cut
     // fog: radiance cache in UAV state, depth pyramid finished
    rhi::Texture* camera(rhi::Cmd& c, rhi::Texture& src, rhi::Texture& motion, rhi::Texture& viewDepth, const PostProcess& p, f32 fov, f32 dt, bool reset); // returns src when nothing is on
private:
    static constexpr u32 kFogW = 160, kFogH = 90, kFogD = 64; vector<gpu::Decal> m_decals; vector<gpu::FogBox> m_boxes; bool m_fog = false, m_fogWas = false; u32 m_ping = 0, m_tilesX = 0, m_tilesY = 0;
    rhi::Buffer b_decals, b_tiles, b_boxes, b_focus; rhi::Texture t_scatter[2], t_fog, t_half, t_blurred, t_cocTiles, t_post[2], t_tiles[2];
};
} // namespace core
