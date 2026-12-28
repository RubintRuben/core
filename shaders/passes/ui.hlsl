// 2D user interface: vertices are pulled from a raw buffer (ImDrawVert: float2 pos, float2 uv, unorm8x4 colour).
#include "include/common.hlsl"
struct Push { float2 scale, offset; uint vertices, vertexOffset, texture, flags; }; // flags: 1 = linear texture (convert to sRGB), 2 = ignore alpha
ConstantBuffer<Push> g : register(b0);
struct V { float4 pos : SV_Position; float2 uv : UV; float4 color : COLOR; };
V vsMain(uint id : SV_VertexID) { ByteAddressBuffer b = ResourceDescriptorHeap[g.vertices]; uint a = (id + g.vertexOffset) * 20; float4 p = asfloat(b.Load4(a)); uint c = b.Load(a + 16); V v; v.pos = float4(p.xy * g.scale + g.offset, 0, 1); v.uv = p.zw; v.color = float4(c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24) / 255.0; return v; }
float4 psMain(V i) : SV_Target { Texture2D<float4> t = ResourceDescriptorHeap[g.texture]; float4 c = t.Sample(s_clamp, i.uv); if (g.flags & 1) c.rgb = select(c.rgb < 0.0031308, c.rgb * 12.92, 1.055 * pow(max(c.rgb, 0), 1 / 2.4) - 0.055); if (g.flags & 2) c.a = 1; c *= i.color; return float4(c.rgb * c.a, c.a); }
