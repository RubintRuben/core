// Core Engine - image decoding (every common format), mip generation and block compression.
#pragma once
#include "base/math.h"

namespace core {
struct Image {
    u32 width = 0, height = 0; bool hdr = false; // hdr: RGBA32F linear, otherwise RGBA8
    vector<u8> pixels;                           // tightly packed
    // Pre-compressed source (DDS, KTX2): format is a DXGI_FORMAT, pixels hold all mips back to back
    u32 blockFormat = 0, mips = 1; bool isHalf = false;
    u8* at(u32 x, u32 y) { return pixels.data() + (size_t(y) * width + x) * (hdr ? 16 : 4); }
    bool valid() const { return width && height && !pixels.empty(); }
};
CORE_API bool decodeImage(span<const u8> bytes, string_view extensionHint, Image& out, string& error, bool allowCompressed = false);
CORE_API bool loadImage(string_view path, Image& out, string& error, bool allowCompressed = false);
CORE_API bool loadHeights(string_view path, u32& w, u32& h, vector<f32>& out, string& error); // first channel as 0..1 with all 16 bits of a PNG; HDR formats as they are
CORE_API bool isImageExtension(string_view ext);
CORE_API bool savePng(string_view path, u32 w, u32 h, const void* rgba8);

enum class TextureUsage : u8 { Color, Linear, Normal, Hdr, Exact, Sprite }; // Exact = sRGB without compression, for pixel art; Sprite = Color that keeps its size; Color = sRGB BC7, Linear = BC7, Normal = BC5, Hdr = RGB9E5
struct TextureHeader { u32 magic, version, format, width, height, mips; u32 flags; u32 dataOffset; f32 average[4]; }; // flags: 1 = has alpha
inline constexpr u32 kTextureMagic = 0x58455443; // CTEX
CORE_API vector<u8> cookTexture(Image& img, TextureUsage usage, u32 maxSize = 4096, bool fast = false); // returns a complete .ctex file; fast: while a finished game loads
CORE_API vector<u8> smallTexture(string_view source, TextureUsage usage, span<const u8> cooked); // what a finished game brings instead: a JPEG file, or the packed .ctex
} // namespace core
