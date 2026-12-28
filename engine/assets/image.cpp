#include "assets/image.h"
#include "assets/assets.h"
#include "base/file.h"
#include "base/jobs.h"
#include "basisu_transcoder.h"
#include "basisu_transcoder_internal.h" // before bc7enc.h, whose macros collide
#include "../zstd/zstd.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "miniz.h"
#define TINYEXR_USE_MINIZ 1
#include "tinyexr.h"
#include "bc7enc.h"
#include "rgbcx.h"
#include <dxgiformat.h>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <mutex>
#include <bit>

extern "C" unsigned char* stbi_write_png_to_mem(const unsigned char* pixels, ptrdiff_t stride, int x, int y, int n, int* outLen);

namespace core {
using Microsoft::WRL::ComPtr;
static const char* kImageExt[] = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".psd", ".gif", ".hdr", ".pic", ".pnm", ".ppm", ".pgm", ".exr", ".dds", ".ktx2", ".basis", ".tif", ".tiff", ".webp", ".heic", ".heif", ".avif", ".jxr", ".wdp", ".ico", ".jfif", ".dng", ".cr2", ".nef"};
bool loadHeights(string_view path, u32& w, u32& h, vector<f32>& out, string& err) {
    vector<u8> b; if (!fs::readFile(path, b)) { err = "cannot read " + string(path); return false; } int x, y, n; if (stbi_is_16_bit_from_memory(b.data(), int(b.size()))) if (u16* p = stbi_load_16_from_memory(b.data(), int(b.size()), &x, &y, &n, 1)) { w = u32(x); h = u32(y); out.resize(size_t(w) * h); for (size_t i = 0; i < out.size(); i++) out[i] = p[i] / 65535.f; stbi_image_free(p); return true; }
    Image img; if (!loadImage(path, img, err)) return false; w = img.width; h = img.height; out.resize(size_t(w) * h); for (size_t i = 0; i < out.size(); i++) out[i] = img.hdr ? reinterpret_cast<const f32*>(img.pixels.data())[i * 4] : img.pixels[i * 4] / 255.f; return true;
}
bool isImageExtension(string_view e) { for (auto* k : kImageExt) if (toLower(e) == k) return true; return false; }

static bool decodeWic(span<const u8> b, Image& o, string& err) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED); CORE_DEFER { if (SUCCEEDED(co)) CoUninitialize(); };
    ComPtr<IWICImagingFactory> f; ComPtr<IWICStream> st; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> fr; ComPtr<IWICFormatConverter> cv;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) || FAILED(f->CreateStream(&st)) || FAILED(st->InitializeFromMemory(const_cast<u8*>(b.data()), DWORD(b.size()))) ||
        FAILED(f->CreateDecoderFromStream(st.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &fr)) || FAILED(f->CreateFormatConverter(&cv)) ||
        FAILED(cv->Initialize(fr.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) { err = "unsupported image format"; return false; }
    cv->GetSize(&o.width, &o.height); o.pixels.resize(size_t(o.width) * o.height * 4); return SUCCEEDED(cv->CopyPixels(nullptr, o.width * 4, UINT(o.pixels.size()), o.pixels.data())) || (err = "WIC decode failed", false);
}
#pragma pack(push, 1)
struct DdsHeader { u32 magic, size, flags, height, width, pitch, depth, mips, res1[11]; struct { u32 size, flags, fourcc, bits, r, g, b, a; } pf; u32 caps[4], res2; };
struct Dds10 { u32 format, dimension, misc, arraySize, misc2; };
#pragma pack(pop)
static u32 blockBytes(u32 f) { return f == DXGI_FORMAT_BC1_UNORM || f == DXGI_FORMAT_BC1_UNORM_SRGB || f == DXGI_FORMAT_BC4_UNORM || f == DXGI_FORMAT_BC4_SNORM ? 8 : 16; }
static size_t mipBytes(u32 f, u32 w, u32 h) { return size_t((w + 3) / 4) * ((h + 3) / 4) * blockBytes(f); }
static bool decompress(Image& o, string& err) { // BC1-BC5, BC7 to RGBA8 (first mip)
    vector<u8> out(size_t(o.width) * o.height * 4, 255); const u8* s = o.pixels.data(); u32 f = o.blockFormat, bb = blockBytes(f); const u32 w = o.width, h = o.height; bool ok = true;
    for (u32 y = 0; y < h; y += 4) for (u32 x = 0; x < w; x += 4, s += bb) {
        u8 px[64]; memset(px, 255, 64);
        switch (f) {
        case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: rgbcx::unpack_bc1(s, px); break;
        case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: rgbcx::unpack_bc3(s, px); break;
        case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: rgbcx::unpack_bc1(s + 8, px); for (int i = 0; i < 16; i++) px[i * 4 + 3] = u8(((s[i / 2] >> (i & 1 ? 4 : 0)) & 15) * 17); break;
        case DXGI_FORMAT_BC4_UNORM: rgbcx::unpack_bc4(s, px, 4); for (int i = 0; i < 16; i++) px[i * 4 + 1] = px[i * 4 + 2] = px[i * 4]; break;
        case DXGI_FORMAT_BC5_UNORM: rgbcx::unpack_bc5(s, px); break;
        case DXGI_FORMAT_BC7_UNORM: case DXGI_FORMAT_BC7_UNORM_SRGB: ok = basist::bc7u::unpack_bc7(s, reinterpret_cast<basist::color_rgba*>(px)); break;
        default: err = format("compressed DDS format %u cannot be converted", f); return false;
        }
        for (u32 j = 0; j < 4 && y + j < h; j++) for (u32 i = 0; i < 4 && x + i < w; i++) memcpy(&out[(size_t(y + j) * w + x + i) * 4], px + (j * 4 + i) * 4, 4);
    }
    if (!ok) { err = "corrupt BC7 data"; return false; }
    o.pixels = std::move(out); o.blockFormat = 0; o.mips = 1; return true;
}
static bool decodeDds(span<const u8> b, Image& o, string& err, bool keep) {
    if (b.size() < sizeof(DdsHeader)) { err = "truncated DDS"; return false; }
    DdsHeader h; memcpy(&h, b.data(), sizeof h); size_t at = sizeof h; u32 f = 0; auto cc = [](const char* s) { u32 v; memcpy(&v, s, 4); return v; };
    if (h.pf.flags & 4) {
        if (h.pf.fourcc == cc("DX10")) { if (b.size() < at + 20) { err = "truncated DDS"; return false; } Dds10 d; memcpy(&d, b.data() + at, sizeof d); at += sizeof d; f = d.format; }
        else if (h.pf.fourcc == cc("DXT1")) f = DXGI_FORMAT_BC1_UNORM; else if (h.pf.fourcc == cc("DXT3")) f = DXGI_FORMAT_BC2_UNORM; else if (h.pf.fourcc == cc("DXT5")) f = DXGI_FORMAT_BC3_UNORM;
        else if (h.pf.fourcc == cc("ATI1") || h.pf.fourcc == cc("BC4U")) f = DXGI_FORMAT_BC4_UNORM; else if (h.pf.fourcc == cc("ATI2") || h.pf.fourcc == cc("BC5U")) f = DXGI_FORMAT_BC5_UNORM;
        else if (h.pf.fourcc == 113) f = DXGI_FORMAT_R16G16B16A16_FLOAT; else if (h.pf.fourcc == 116) f = DXGI_FORMAT_R32G32B32A32_FLOAT;
    }
    o.width = h.width; o.height = h.height; if (!o.width || !o.height || o.width > 32768 || o.height > 32768) { err = "bad DDS size"; return false; } size_t n = size_t(o.width) * o.height; const u8* p = b.data() + at; size_t left = b.size() - at;
    bool bc = (f >= DXGI_FORMAT_BC1_UNORM && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_UF16 && f <= DXGI_FORMAT_BC7_UNORM_SRGB);
    if (bc) {
        u32 mips = max(1u, h.mips), m = 0; size_t total = 0; for (; m < mips; m++) { size_t s = mipBytes(f, max(1u, o.width >> m), max(1u, o.height >> m)); if (total + s > left) break; total += s; }
        if (!m) { err = "truncated DDS"; return false; } o.blockFormat = f; o.mips = m; o.pixels.assign(p, p + total); return keep ? true : decompress(o, err);
    }
    if (f == DXGI_FORMAT_R32G32B32A32_FLOAT && left >= n * 16) { o.hdr = true; o.pixels.assign(p, p + n * 16); return true; }
    if (f == DXGI_FORMAT_R16G16B16A16_FLOAT && left >= n * 8) { o.hdr = true; o.pixels.resize(n * 16); auto* s = reinterpret_cast<const u16*>(p); auto* d = reinterpret_cast<f32*>(o.pixels.data()); for (size_t i = 0; i < n * 4; i += 4) _mm_storeu_ps(d + i, _mm_cvtph_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(s + i)))); return true; }
    u32 bits = h.pf.bits; u32 masks[4] = {h.pf.r, h.pf.g, h.pf.b, h.pf.a}; if (f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) { bits = 32; masks[0] = 0xFF; masks[1] = 0xFF00; masks[2] = 0xFF0000; masks[3] = 0xFF000000; } if (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) { bits = 32; masks[0] = 0xFF0000; masks[1] = 0xFF00; masks[2] = 0xFF; masks[3] = 0xFF000000; }
    if ((bits != 32 && bits != 24 && bits != 16 && bits != 8) || left < n * bits / 8) { err = "unsupported DDS pixel format"; return false; }
    o.pixels.resize(n * 4); if (bits == 8 && !masks[0]) masks[0] = masks[1] = masks[2] = 0xFF;
    for (size_t i = 0; i < n; i++) { u32 v = 0; memcpy(&v, p + i * bits / 8, bits / 8); for (int c = 0; c < 4; c++) { u32 m = masks[c]; u32 r = 255; if (m) { int sh = std::countr_zero(m); u32 mx = m >> sh; r = ((v & m) >> sh) * 255 / mx; } else if (c < 3) r = 0; o.pixels[i * 4 + c] = u8(r); } }
    return true;
}
// KTX2 with ordinary pixels or BC blocks instead of Basis Universal: rewritten as DDS, so that there is one reader for both
static bool decodePlainKtx2(span<const u8> b, u32 vk, Image& o, string& err, bool keep) {
    static const u32 table[][2] = {{37, 28}, {43, 29}, {44, 87}, {50, 91}, {97, 10}, {109, 2}, {131, 71}, {132, 72}, {133, 71}, {134, 72}, {135, 74}, {136, 75}, {137, 77}, {138, 78}, {139, 80}, {140, 81}, {141, 83}, {142, 84}, {143, 95}, {144, 96}, {145, 98}, {146, 99}}; // VkFormat, DXGI_FORMAT
    struct Head { u8 id[12]; u32 format, typeSize, width, height, depth, layers, faces, levels, compression; u32 index[4]; u64 global[2]; } h; struct Level { u64 at, size, raw; }; static_assert(sizeof(Head) == 80); memcpy(&h, b.data(), sizeof h);
    DdsHeader d{}; Dds10 x{}; memcpy(&d.magic, "DDS ", 4); d.size = 124; d.width = h.width; d.height = h.height; d.mips = max(h.levels, 1u); d.pf.size = 32; x.dimension = 3; x.arraySize = 1; for (auto& t : table) if (t[0] == vk) x.format = t[1];
    if (x.format) { d.pf.flags = 4; memcpy(&d.pf.fourcc, "DX10", 4); } else if (vk == 9 || vk == 15) { d.pf.bits = 8; d.pf.r = 0xFF; } else if (vk == 16 || vk == 22) { d.pf.bits = 16; d.pf.r = 0xFF; d.pf.g = 0xFF00; } else if (vk == 23 || vk == 29) { d.pf.bits = 24; d.pf.r = 0xFF; d.pf.g = 0xFF00; d.pf.b = 0xFF0000; } else { err = format("KTX2 pixel format %u is not supported", vk); return false; }
    if (h.compression != 0 && h.compression != 2) { err = "KTX2 compression is not supported"; return false; } if (d.mips > 16 || b.size() < sizeof h + d.mips * sizeof(Level)) { err = "truncated KTX2"; return false; }
    vector<u8> f(sizeof d + (x.format ? sizeof x : 0)); memcpy(f.data(), &d, sizeof d); if (x.format) memcpy(f.data() + sizeof d, &x, sizeof x);
    for (u32 i = 0; i < d.mips; i++) {
        Level l; memcpy(&l, b.data() + sizeof h + i * sizeof l, sizeof l); if (l.at > b.size() || l.size > b.size() - l.at || l.raw > (1ull << 31)) { err = "truncated KTX2"; return false; } const u8* p = b.data() + l.at;
        if (h.compression == 0) f.insert(f.end(), p, p + l.size); else { size_t at = f.size(); f.resize(at + l.raw); if (ZSTD_isError(ZSTD_decompress(f.data() + at, l.raw, p, l.size))) { err = "damaged KTX2 data"; return false; } }
    }
    return decodeDds(f, o, err, keep);
}
static bool decodeKtx2(span<const u8> b, Image& o, string& err, bool keep) {
    static std::once_flag once; std::call_once(once, [] { basist::basisu_transcoder_init(); }); basist::ktx2_transcoder t;
    if (b.size() < 80) { err = "truncated KTX2"; return false; } u32 vk; memcpy(&vk, b.data() + 12, 4); if (vk) return decodePlainKtx2(b, vk, o, err, keep);
    if (!t.init(b.data(), u32(b.size())) || !t.start_transcoding()) { err = "unsupported KTX2 file"; return false; }
    o.width = t.get_width(); o.height = t.get_height(); auto fmt = keep ? basist::transcoder_texture_format::cTFBC7_RGBA : basist::transcoder_texture_format::cTFRGBA32; u32 levels = keep ? max(1u, t.get_levels()) : 1; o.pixels.clear();
    for (u32 l = 0; l < levels; l++) { u32 w = max(1u, o.width >> l), h = max(1u, o.height >> l); size_t bytes = keep ? mipBytes(DXGI_FORMAT_BC7_UNORM, w, h) : size_t(w) * h * 4, at = o.pixels.size(); o.pixels.resize(at + bytes); if (!t.transcode_image_level(l, 0, 0, o.pixels.data() + at, u32(keep ? bytes / 16 : size_t(w) * h), fmt)) { err = "KTX2 transcoding failed"; return false; } }
    if (keep) { o.blockFormat = DXGI_FORMAT_BC7_UNORM; o.mips = levels; } return true;
}
bool decodeImage(span<const u8> b, string_view hint, Image& o, string& err, bool keep) {
    o = {}; if (b.size() < 8) { err = "empty image"; return false; }
    if (!memcmp(b.data(), "DDS ", 4)) return decodeDds(b, o, err, keep);
    if (!memcmp(b.data(), "\xABKTX 20\xBB", 8)) return decodeKtx2(b, o, err, keep);
    if (!memcmp(b.data(), "\x76\x2f\x31\x01", 4)) {
        f32* px = nullptr; const char* e = nullptr; int w, h; if (LoadEXRFromMemory(&px, &w, &h, b.data(), b.size(), &e) != TINYEXR_SUCCESS) { err = e ? e : "EXR error"; if (e) FreeEXRErrorMessage(e); return false; }
        o.width = u32(w); o.height = u32(h); o.hdr = true; o.pixels.assign(reinterpret_cast<u8*>(px), reinterpret_cast<u8*>(px) + size_t(w) * h * 16); free(px); return true;
    }
    int w, h, n; const int len = int(b.size());
    if (stbi_is_hdr_from_memory(b.data(), len)) { f32* p = stbi_loadf_from_memory(b.data(), len, &w, &h, &n, 4); if (!p) { err = stbi_failure_reason(); return false; } o.width = u32(w); o.height = u32(h); o.hdr = true; o.pixels.assign(reinterpret_cast<u8*>(p), reinterpret_cast<u8*>(p) + size_t(w) * h * 16); stbi_image_free(p); return true; }
    if (u8* p = stbi_load_from_memory(b.data(), len, &w, &h, &n, 4)) { o.width = u32(w); o.height = u32(h); o.pixels.assign(p, p + size_t(w) * h * 4); stbi_image_free(p); return true; }
    return decodeWic(b, o, err);
}
bool loadImage(string_view path, Image& o, string& err, bool keep) { fs::MappedFile f; if (!f.open(path) && !f.open(assets::sourcePath(path))) { /* game code may give the path in the project */ err = "cannot open " + string(path); return false; } return decodeImage({f.data(), f.size()}, fs::extension(path), o, err, keep); }
bool savePng(string_view path, u32 w, u32 h, const void* px) {
    int len = 0; stbi_write_png_compression_level = 5; u8* p = stbi_write_png_to_mem(static_cast<const u8*>(px), int(w * 4), int(w), int(h), 4, &len); if (!p) return false; bool ok = fs::writeFile(path, p, size_t(len)); free(p); return ok;
}

// ---- mips and compression ---------------------------------------------------------------------------------------
static f32 s_toLinear[256]; static u8 s_toSrgb[4097]; static std::once_flag s_tables;
static void initTables() {
    for (int i = 0; i < 256; i++) { f32 c = f32(i) / 255; s_toLinear[i] = c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f); }
    for (int i = 0; i <= 4096; i++) { f32 c = f32(i) / 4096; s_toSrgb[i] = u8(saturate(c <= .0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - .055f) * 255 + .5f); }
    rgbcx::init(rgbcx::bc1_approx_mode::cBC1Ideal); bc7enc_compress_block_init();
}
static Image halve(const Image& s, TextureUsage usage) {
    Image d; d.width = max(1u, s.width / 2); d.height = max(1u, s.height / 2); d.hdr = s.hdr; d.pixels.resize(size_t(d.width) * d.height * (s.hdr ? 16 : 4));
    jobs::parallelFor(d.height, 32, [&](u32 y) {
        // Exact area filter for odd sizes: 2 or 3 source texels per target texel
        if (!s.hdr && !(s.width & 1) && !(s.height & 1)) { // the usual case: four texels become one
            u8* o = d.pixels.data() + size_t(y) * d.width * 4; const u8 *a = s.pixels.data() + size_t(y) * 2 * s.width * 4, *b = a + size_t(s.width) * 4; for (u32 x = 0; x < d.width; x++, o += 4, a += 8, b += 8) {
                const u32 alpha = a[3] + a[7] + b[3] + b[7]; o[3] = u8((alpha + 2) / 4);
                if (usage == TextureUsage::Normal) { const float3 n = normalize(float3(f32(a[0] + a[4] + b[0] + b[4]), f32(a[1] + a[5] + b[1] + b[5]), f32(a[2] + a[6] + b[2] + b[6])) - float3(510)); o[0] = u8(n.x * 127.5f + 128.f); o[1] = u8(n.y * 127.5f + 128.f); o[2] = u8(n.z * 127.5f + 128.f); }
                else if (usage != TextureUsage::Color) for (int c = 0; c < 3; c++) o[c] = u8((a[c] + a[c + 4] + b[c] + b[c + 4] + 2) / 4);
                else if (alpha == 1020) for (int c = 0; c < 3; c++) o[c] = s_toSrgb[int((s_toLinear[a[c]] + s_toLinear[a[c + 4]] + s_toLinear[b[c]] + s_toLinear[b[c + 4]]) * 1024)];
                else { const f32 w[4] = {a[3] / 255.f + 1e-3f, a[7] / 255.f + 1e-3f, b[3] / 255.f + 1e-3f, b[7] / 255.f + 1e-3f}, k = 4096 / (w[0] + w[1] + w[2] + w[3]); for (int c = 0; c < 3; c++) o[c] = s_toSrgb[int(min((s_toLinear[a[c]] * w[0] + s_toLinear[a[c + 4]] * w[1] + s_toLinear[b[c]] * w[2] + s_toLinear[b[c + 4]] * w[3]) * k, 4096.f))]; } } return; }
        const f32 sy = f32(s.height) / f32(d.height), sx = f32(s.width) / f32(d.width);
        for (u32 x = 0; x < d.width; x++) {
            u32 x0 = u32(f32(x) * sx), x1 = min(s.width - 1, max(x0, u32(std::ceil(f32(x + 1) * sx)) - 1)), y0 = u32(f32(y) * sy), y1 = min(s.height - 1, max(y0, u32(std::ceil(f32(y + 1) * sy)) - 1)); f32 a[4] = {}, w = 0, wc = 0;
            for (u32 j = y0; j <= y1; j++) for (u32 i = x0; i <= x1; i++) {
                w++;
                if (s.hdr) { const f32* p = reinterpret_cast<const f32*>(s.pixels.data()) + (size_t(j) * s.width + i) * 4; for (int c = 0; c < 4; c++) a[c] += p[c]; }
                else { const u8* p = s.pixels.data() + (size_t(j) * s.width + i) * 4; f32 al = usage == TextureUsage::Color ? f32(p[3]) / 255 + 1e-3f : 1; wc += al; for (int c = 0; c < 3; c++) a[c] += (usage == TextureUsage::Color ? s_toLinear[p[c]] : f32(p[c]) / 255) * al; a[3] += f32(p[3]) / 255; }
            }
            if (s.hdr) { f32* o = reinterpret_cast<f32*>(d.pixels.data()) + (size_t(y) * d.width + x) * 4; for (int c = 0; c < 4; c++) o[c] = a[c] / w; continue; }
            u8* o = d.pixels.data() + (size_t(y) * d.width + x) * 4; for (int c = 0; c < 3; c++) a[c] /= wc; a[3] /= w;
            if (usage == TextureUsage::Normal) { float3 n = normalize(float3(a[0], a[1], a[2]) * 2.f - float3(1)); a[0] = n.x * .5f + .5f; a[1] = n.y * .5f + .5f; a[2] = n.z * .5f + .5f; }
            for (int c = 0; c < 3; c++) o[c] = usage == TextureUsage::Color ? s_toSrgb[int(saturate(a[c]) * 4096)] : u8(saturate(a[c]) * 255 + .5f); o[3] = u8(saturate(a[3]) * 255 + .5f);
        }
    });
    return d;
}
static u32 packRgb9e5(const f32* p) {
    f32 r = clamp(p[0], 0.f, 65408.f), g = clamp(p[1], 0.f, 65408.f), b = clamp(p[2], 0.f, 65408.f), m = max(r, max(g, b)); int e = m > 0 ? max(-16, int(std::floor(std::log2(m)))) + 16 : 0; f32 d = std::exp2(f32(e - 24)); if (int(m / d + .5f) == 512) { d *= 2; e++; }
    return u32(r / d + .5f) | u32(g / d + .5f) << 9 | u32(b / d + .5f) << 18 | u32(e) << 27;
}
void compressFast(const Image& s, u32 format, u8* out); // fastbc.cpp
static void compress(const Image& s, u32 format, vector<u8>& out, bool fast) {
    size_t at = out.size();
    if (format == DXGI_FORMAT_R9G9B9E5_SHAREDEXP) { size_t n = size_t(s.width) * s.height; out.resize(at + n * 4); u32* d = reinterpret_cast<u32*>(out.data() + at); const f32* p = reinterpret_cast<const f32*>(s.pixels.data()); jobs::parallelFor(u32(n), 16384, [&](u32 i) { d[i] = packRgb9e5(p + size_t(i) * 4); }); return; }
    if (format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) { out.insert(out.end(), s.pixels.begin(), s.pixels.end()); return; }
    u32 bw = (s.width + 3) / 4, bh = (s.height + 3) / 4; out.resize(at + size_t(bw) * bh * 16); u8* d = out.data() + at; if (fast) { compressFast(s, format, d); return; }
    bc7enc_compress_block_params bp; bc7enc_compress_block_params_init(&bp); bp.m_max_partitions = 0; bp.m_uber_level = 0; bp.m_try_least_squares = true; if (format == DXGI_FORMAT_BC7_UNORM_SRGB) bc7enc_compress_block_params_init_perceptual_weights(&bp); else bc7enc_compress_block_params_init_linear_weights(&bp);
    jobs::parallelFor(bh, 4, [&](u32 by) {
        for (u32 bx = 0; bx < bw; bx++) {
            u8 px[64]; for (u32 j = 0; j < 4; j++) for (u32 i = 0; i < 4; i++) memcpy(px + (j * 4 + i) * 4, s.pixels.data() + (size_t(min(by * 4 + j, s.height - 1)) * s.width + min(bx * 4 + i, s.width - 1)) * 4, 4);
            u8* o = d + (size_t(by) * bw + bx) * 16; if (format == DXGI_FORMAT_BC5_UNORM) rgbcx::encode_bc5(o, px, 0, 1, 4); else bc7enc_compress_block(o, px, &bp);
        }
    });
}
vector<u8> cookTexture(Image& img, TextureUsage usage, u32 maxSize, bool fast) {
    std::call_once(s_tables, initTables); const bool exact = usage == TextureUsage::Exact || (usage == TextureUsage::Sprite && ((img.width & 3) || (img.height & 3))); if (exact || usage == TextureUsage::Sprite) usage = TextureUsage::Color; TextureHeader h{}; h.magic = kTextureMagic; h.version = 2; h.dataOffset = sizeof h; vector<u8> out(sizeof h);
    if (img.blockFormat && ((img.width & 3) || (img.height & 3) || (img.mips == 1 && max(img.width, img.height) > 4))) { string e; if (!decompress(img, e) && ((img.width & 3) || (img.height & 3))) return out; } // compressed again, with smaller versions and a size D3D12 accepts
    if (string e; exact && img.blockFormat) decompress(img, e); if (img.blockFormat) { // already compressed: pass through
        u32 f = img.blockFormat; if (usage == TextureUsage::Color) { if (f == DXGI_FORMAT_BC1_UNORM) f = DXGI_FORMAT_BC1_UNORM_SRGB; if (f == DXGI_FORMAT_BC2_UNORM) f = DXGI_FORMAT_BC2_UNORM_SRGB; if (f == DXGI_FORMAT_BC3_UNORM) f = DXGI_FORMAT_BC3_UNORM_SRGB; if (f == DXGI_FORMAT_BC7_UNORM) f = DXGI_FORMAT_BC7_UNORM_SRGB; }
        h.format = f; h.width = img.width; h.height = img.height; h.mips = img.mips; h.average[0] = h.average[1] = h.average[2] = .5f; h.average[3] = 1; h.flags = 1; Image s; s.width = img.width; s.height = img.height; size_t at = 0; for (u32 k = 0; k + 1 < img.mips && max(s.width, s.height) > 128; k++) { at += mipBytes(img.blockFormat, s.width, s.height); s.width = max(1u, s.width / 2); s.height = max(1u, s.height / 2); }
        s.blockFormat = img.blockFormat; s.pixels.assign(img.pixels.begin() + at, img.pixels.begin() + at + mipBytes(s.blockFormat, s.width, s.height)); if (string e; decompress(s, e)) { f64 sum[4] = {}; h.flags = 0; for (size_t i = 0; i < s.pixels.size(); i += 4) { f64 a = usage == TextureUsage::Color ? s.pixels[i + 3] / 255. : 1; if (s.pixels[i + 3] < 250) h.flags = 1; sum[3] += s.pixels[i + 3] / 255.; for (int c = 0; c < 3; c++) sum[c] += a * (usage == TextureUsage::Color ? s_toLinear[s.pixels[i + c]] : s.pixels[i + c] / 255.f); } f64 n = s.pixels.size() / 4., w = usage == TextureUsage::Color ? max(sum[3], 1e-3) : n; for (int c = 0; c < 3; c++) h.average[c] = f32(sum[c] / w); h.average[3] = f32(sum[3] / n); }
        out.insert(out.end(), img.pixels.begin(), img.pixels.end()); memcpy(out.data(), &h, sizeof h); return out;
    }
    if (!img.hdr && usage == TextureUsage::Hdr) usage = TextureUsage::Color;
    if (img.hdr && usage != TextureUsage::Hdr) { Image c; c.width = img.width; c.height = img.height; c.pixels.resize(size_t(c.width) * c.height * 4); const f32* p = reinterpret_cast<const f32*>(img.pixels.data()); for (size_t i = 0; i < c.pixels.size(); i++) c.pixels[i] = usage == TextureUsage::Color && (i & 3) != 3 ? s_toSrgb[int(saturate(p[i]) * 4096)] : u8(saturate(p[i]) * 255 + .5f); img = std::move(c); }
    while (max(img.width, img.height) > maxSize) img = halve(img, usage);
    h.format = usage == TextureUsage::Color ? DXGI_FORMAT_BC7_UNORM_SRGB : usage == TextureUsage::Linear ? DXGI_FORMAT_BC7_UNORM : usage == TextureUsage::Normal ? DXGI_FORMAT_BC5_UNORM : DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
    if (exact && usage == TextureUsage::Color) h.format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; const bool bc = usage != TextureUsage::Hdr && !(exact && usage == TextureUsage::Color);
    if (bc && ((img.width & 3) || (img.height & 3))) { // D3D12 needs block aligned top level sizes
        Image r; r.width = max(4u, alignUp(img.width, 4u)); r.height = max(4u, alignUp(img.height, 4u)); r.pixels.resize(size_t(r.width) * r.height * 4);
        for (u32 y = 0; y < r.height; y++) for (u32 x = 0; x < r.width; x++) { f32 fx = (f32(x) + .5f) * f32(img.width) / f32(r.width) - .5f, fy = (f32(y) + .5f) * f32(img.height) / f32(r.height) - .5f; i32 x0 = i32(std::floor(fx)), y0 = i32(std::floor(fy)); f32 tx = fx - f32(x0), ty = fy - f32(y0); auto s = [&](i32 i, i32 j) { return img.at(u32(clamp(i, 0, i32(img.width) - 1)), u32(clamp(j, 0, i32(img.height) - 1))); }; for (int c = 0; c < 4; c++) *(r.at(x, y) + c) = u8(lerp(lerp(s(x0, y0)[c], s(x0 + 1, y0)[c], tx), lerp(s(x0, y0 + 1)[c], s(x0 + 1, y0 + 1)[c], tx), ty) + .5f); }
        img = std::move(r);
    }
    h.width = img.width; h.height = img.height; if (!img.hdr) for (size_t i = 3; i < img.pixels.size(); i += 4) if (img.pixels[i] < 250) { h.flags |= 1; break; }
    fast |= !(h.flags & 1); /* without transparency the quick way is even a little closer to the original */ for (;;) {
        compress(img, h.format, out, fast); h.mips++;
        if (img.width == 1 && img.height == 1) { for (int c = 0; c < 4; c++) h.average[c] = img.hdr ? reinterpret_cast<f32*>(img.pixels.data())[c] : usage == TextureUsage::Color && c < 3 ? s_toLinear[img.pixels[c]] : f32(img.pixels[c]) / 255; break; }
        img = halve(img, usage);
    }
    memcpy(out.data(), &h, sizeof h); return out;
}
vector<u8> smallTexture(string_view source, TextureUsage usage, span<const u8> cooked) {
    vector<u8> packed = fs::pack(cooked); if (source.empty() || (usage != TextureUsage::Color && usage != TextureUsage::Linear && usage != TextureUsage::Normal)) return packed; const string x = fs::extension(source); const TextureHeader& h = *reinterpret_cast<const TextureHeader*>(cooked.data()); if (h.flags & 1) return packed; vector<u8> b;
    if ((x == ".jpg" || x == ".jpeg") && fs::readFile(source, b)) { int w = 0, hh = 0, n = 0; if (stbi_info_from_memory(b.data(), int(b.size()), &w, &hh, &n) && max(w, hh) <= 4096 && b.size() < packed.size()) return b; }
    Image i; string e; if (!loadImage(source, i, e, true) || i.hdr || i.blockFormat || max(i.width, i.height) > 4096 || min(i.width, i.height) < 64) return packed; vector<u8> rgb(size_t(i.width) * i.height * 3); for (size_t k = 0, n = size_t(i.width) * i.height; k < n; k++) memcpy(&rgb[k * 3], &i.pixels[k * 4], 3);
    b.clear(); stbi_write_jpg_to_func([](void* to, void* d, int n) { auto* v = static_cast<vector<u8>*>(to); v->insert(v->end(), static_cast<u8*>(d), static_cast<u8*>(d) + n); }, &b, int(i.width), int(i.height), 3, rgb.data(), 94); return !b.empty() && b.size() * 4 < packed.size() * 3 ? b : packed;
}
} // namespace core
