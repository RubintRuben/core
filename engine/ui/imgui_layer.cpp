#include "ui/imgui_layer.h"
#include "base/file.h"
#include "imgui_impl_win32.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace core::gui {
f32 g_scale = 1;
static struct { bool win32 = false; ImFont* fonts[3] = {}; rhi::Pipeline* pipe = nullptr; rhi::Buffer vb[rhi::kFrames], ib[rhi::kFrames]; u64 prepared = ~0ull; string ini; } s;
void init(void* hwnd, f32 dpi) {
    IMGUI_CHECKVERSION(); ImGui::CreateContext(); auto& io = ImGui::GetIO(); io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures; io.BackendRendererName = "CoreEngine"; io.IniFilename = nullptr; io.ConfigWindowsMoveFromTitleBarOnly = true; g_scale = dpi; if (hwnd) s.win32 = ImGui_ImplWin32_Init(hwnd);
    const string dir = "C:/Windows/Fonts/"; auto add = [&](const char* file, const ImWchar* ranges = nullptr, bool merge = false, f32 y = 0, f32 size = 0) -> ImFont* { (void)ranges; if (!fs::exists(dir + file)) return nullptr; ImFontConfig c; c.MergeMode = merge; c.GlyphOffset.y = y; c.GlyphMinAdvanceX = 0; return io.Fonts->AddFontFromFileTTF((dir + file).c_str(), size, &c); };
    const char* icons = fs::exists(dir + "SegoeIcons.ttf") ? "SegoeIcons.ttf" : "segmdl2.ttf"; s.fonts[0] = add("segoeui.ttf", nullptr, false, 0, 15); if (!s.fonts[0]) s.fonts[0] = io.Fonts->AddFontDefault(); else add(icons, nullptr, true, 2.5f, 13); s.fonts[1] = add("seguisb.ttf", nullptr, false, 0, 15); if (s.fonts[1]) add(icons, nullptr, true, 2.5f, 13); else s.fonts[1] = s.fonts[0]; s.fonts[2] = add("consola.ttf", nullptr, false, 0, 13); if (!s.fonts[2]) s.fonts[2] = s.fonts[0]; ImGui::GetStyle().FontSizeBase = 15; ImGui::GetStyle().FontScaleDpi = dpi;
    rhi::MeshPipelineDesc d; d.file = "passes/ui.hlsl"; d.vs = "vsMain"; d.ps = "psMain"; d.rtv = {DXGI_FORMAT_R8G8B8A8_UNORM}; d.cull = D3D12_CULL_MODE_NONE; d.depthWrite = false; d.depthFunc = D3D12_COMPARISON_FUNC_ALWAYS; d.blend = true; s.pipe = rhi::graphicsPipeline(d);
}
void shutdown() {
    if (!ImGui::GetCurrentContext()) return; for (ImTextureData* t : ImGui::GetPlatformIO().Textures) if (auto* x = static_cast<rhi::Texture*>(t->BackendUserData)) { rhi::destroy(*x); delete x; t->BackendUserData = nullptr; t->SetTexID(ImTextureID_Invalid); t->SetStatus(ImTextureStatus_Destroyed); } for (u32 i = 0; i < rhi::kFrames; i++) { rhi::destroy(s.vb[i]); rhi::destroy(s.ib[i]); } if (s.win32) ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); s = {};
}
void newFrame(u32 w, u32 h, f32 dt) { auto& io = ImGui::GetIO(); if (s.win32) ImGui_ImplWin32_NewFrame(); io.DisplaySize = {f32(w), f32(h)}; io.DeltaTime = max(dt, 1e-4f); ImGui::NewFrame(); }
void endFrame() { ImGui::Render(); s.prepared = ~0ull; }
ImTextureID texture(const rhi::Texture& t, bool linear, bool opaque) { return ImTextureID(u64(t.srv) + 1 | (linear ? 1ull << 40 : 0) | (opaque ? 1ull << 41 : 0)); }
bool message(void* h, u32 m, u64 w, i64 l) { return ImGui::GetCurrentContext() && s.win32 && ImGui_ImplWin32_WndProcHandler(HWND(h), m, w, l); }
ImFont* font(int w) { return s.fonts[clamp(w, 0, 2)]; }
static void updateTexture(rhi::Cmd& c, ImTextureData* t) {
    auto* x = static_cast<rhi::Texture*>(t->BackendUserData);
    if (t->Status == ImTextureStatus_WantDestroy) { if (t->UnusedFrames < int(rhi::kFrames)) return; if (x) { rhi::destroy(*x); delete x; } t->BackendUserData = nullptr; t->SetTexID(ImTextureID_Invalid); t->SetStatus(ImTextureStatus_Destroyed); return; }
    ImTextureRect r = t->UpdateRect; if (t->Status == ImTextureStatus_WantCreate) { x = new rhi::Texture(rhi::createTexture({.width = u32(t->Width), .height = u32(t->Height), .format = DXGI_FORMAT_R8G8B8A8_UNORM, .name = "ui atlas"})); t->BackendUserData = x; t->SetTexID(texture(*x)); r = {0, 0, (unsigned short)t->Width, (unsigned short)t->Height}; } if (!r.w || !r.h) { t->SetStatus(ImTextureStatus_OK); return; }
    u32 pitch = alignUp(u32(r.w) * 4, 256u); auto up = rhi::allocUpload(u64(pitch) * r.h, 512); for (int y = 0; y < r.h; y++) memcpy(static_cast<u8*>(up.cpu) + size_t(y) * pitch, t->GetPixelsAt(r.x, r.y + y), size_t(r.w) * 4);
    c.transition(*x, D3D12_RESOURCE_STATE_COPY_DEST); c.flush(); D3D12_TEXTURE_COPY_LOCATION d{x->res.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, q{up.res, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; q.PlacedFootprint = {up.offset, {DXGI_FORMAT_R8G8B8A8_UNORM, UINT(r.w), UINT(r.h), 1, pitch}}; c.list->CopyTextureRegion(&d, r.x, r.y, 0, &q, nullptr); c.transition(*x, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE); t->SetStatus(ImTextureStatus_OK);
}
void render(rhi::Cmd& c, rhi::Texture& target, bool clear) {
    ImDrawData* d = ImGui::GetDrawData(); u32 f = rhi::frameSlot(); if (!d) return;
    if (s.prepared != rhi::frameIndex()) {
        s.prepared = rhi::frameIndex(); if (d->Textures) for (ImTextureData* t : *d->Textures) if (t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_Destroyed) updateTexture(c, t); u64 nv = max(d->TotalVtxCount, 1) * sizeof(ImDrawVert), ni = max(d->TotalIdxCount, 1) * sizeof(ImDrawIdx);
        if (s.vb[f].size < nv) { rhi::destroy(s.vb[f]); s.vb[f] = rhi::createBuffer({.size = alignUp<u64>(nv * 2, 65536), .memory = rhi::Memory::Upload, .name = "ui vertices"}); } if (s.ib[f].size < ni) { rhi::destroy(s.ib[f]); s.ib[f] = rhi::createBuffer({.size = alignUp<u64>(ni * 2, 65536), .memory = rhi::Memory::Upload, .noViews = true, .name = "ui indices"}); }
        u8 *v = s.vb[f].mapped, *i = s.ib[f].mapped; for (ImDrawList* l : d->CmdLists) { memcpy(v, l->VtxBuffer.Data, l->VtxBuffer.Size * sizeof(ImDrawVert)); memcpy(i, l->IdxBuffer.Data, l->IdxBuffer.Size * sizeof(ImDrawIdx)); v += l->VtxBuffer.Size * sizeof(ImDrawVert); i += l->IdxBuffer.Size * sizeof(ImDrawIdx); }
    }
    c.bindGlobals(0); const f32 bg[4] = {.078f, .082f, .094f, 1}; c.beginRender({&target}, nullptr, false, clear ? bg : nullptr); struct { float2 scale, offset; u32 vb, vo, tex, flags; } p; p.scale = {2 / d->DisplaySize.x, -2 / d->DisplaySize.y}; p.offset = {-1, 1}; p.vb = s.vb[f].srv; D3D12_INDEX_BUFFER_VIEW ib{s.ib[f].va, UINT(s.ib[f].size), sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT}; u32 vo = 0, io = 0;
    for (ImDrawList* l : d->CmdLists) {
        for (const ImDrawCmd& q : l->CmdBuffer) {
            if (q.UserCallback) continue; /* custom callbacks are not used */ D3D12_RECT sc{LONG(max(q.ClipRect.x, 0.f)), LONG(max(q.ClipRect.y, 0.f)), LONG(min(q.ClipRect.z, f32(target.width))), LONG(min(q.ClipRect.w, f32(target.height)))}; if (sc.right <= sc.left || sc.bottom <= sc.top) continue; u64 id = q.GetTexID(); if (!id) continue;
            p.tex = u32(id & 0xFFFFFFFF) - 1; p.flags = (id >> 40 & 1) | (id >> 41 & 1) << 1; p.vo = vo + q.VtxOffset; c.graphics(s.pipe, &p, sizeof p); c.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); c.list->IASetIndexBuffer(&ib); c.list->RSSetScissorRects(1, &sc); c.list->DrawIndexedInstanced(q.ElemCount, 1, io + q.IdxOffset, 0, 0);
        } vo += l->VtxBuffer.Size; io += l->IdxBuffer.Size; }
    c.viewport(target.width, target.height);
}
} // namespace core::gui
