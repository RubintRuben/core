// Ground with four layers. They follow slope and height by themselves; painted layers (terrain.paint) go on top. Works without any texture, better with them.
//! datamap splat filled in by the terrain
//! texture grass layer 0
//! normalmap grassNormal
//! color grassColor 0.075,0.088,0.034 multiplies the texture
//! float grassRepeat 4 0.1..500 metres
//! texture rock layer 1, on steep slopes
//! normalmap rockNormal
//! color rockColor 0.2,0.18,0.16
//! float rockRepeat 9 0.1..500
//! texture earth layer 2, where water runs and below beachHeight
//! normalmap earthNormal
//! color earthColor 0.2,0.15,0.1
//! float earthRepeat 5 0.1..500
//! texture snow layer 3, above snowHeight
//! normalmap snowNormal
//! color snowColor 0.82,0.85,0.9
//! float snowRepeat 6 0.1..500
//! float rockSlope 36 0..90 degrees where rock starts
//! float snowHeight 100000 world height in metres
//! float beachHeight -100000 world height in metres
//! float bump 1 0..4 strength of the normal maps and of the built-in relief
struct Layer { float3 color; float3 normal; float roughness; };
Layer ground(uint t, uint n, float3 c, float repeat, float rough, float grain, SurfaceInput i, float bump) { // texture projected from above, or noise
    Layer l; l.color = c; l.normal = i.normal; l.roughness = rough; const float2 p = i.position.xz; const float far = saturate(i.pixelSize * 0.6);
    if (t != NO_INDEX) { l.color *= texTop(t, repeat, i).rgb * lerp(1, texTop(t, repeat * 5.3, i).rgb * 1.6, 0.35); } else if (far < 1) l.color *= lerp(0.55 + 0.9 * fbm(p * grain, 4), 1, far);
    if (n != NO_INDEX) l.normal = topToWorld(unpackNormal(texTop(n, repeat, i), bump), i.normal); else if (i.primary && far < 1) { const float e = max(0.02, i.pixelSize), h = fbm(p * grain * 0.7, 4); l.normal = normalize(i.normal + float3(h - fbm((p + float2(e, 0)) * grain * 0.7, 4), 0, h - fbm((p + float2(0, e)) * grain * 0.7, 4)) / e * 0.035 * bump * (1 - far)); } return l;
}
void surface(inout Surface s, Params p, SurfaceInput i) {
    const float3 w = i.position; const float big = fbm(w.xz * 0.013, 4), mid = noise(w.xz * 0.21), slope = degrees(acos(saturate(i.normal.y))) + (mid - 0.5) * 14 + (big - 0.5) * 10; float4 a = 0;
    a.y = smoothstep(p.rockSlope - 5, p.rockSlope + 5, slope); a.w = smoothstep(-12, 12, w.y - p.snowHeight + (big - 0.5) * 60) * (1 - smoothstep(38, 55, slope)); a.z = 1 - smoothstep(-0.6, 0.9, w.y - p.beachHeight - (mid - 0.5)); a.y *= 1 - a.w * 0.6; a.z *= 1 - a.y; a.x = saturate(1 - a.y - a.z - a.w);
    if (hasTex(p.splat)) { const float4 k = saturate(tex(p.splat, i.uv, i) * 1.02 - 0.01); const float sum = min(dot(k, 1), 1); a = a * (1 - sum) + k; } a = pow(saturate(a), 1.5); a /= max(dot(a, 1), 1e-4);
    float3 c = 0, n = 0; float r = 0;
    if (a.x > 0.01) { Layer l = ground(p.grass, p.grassNormal, p.grassColor * lerp(float3(1.25, 1.1, 0.75), float3(0.8, 0.95, 0.9), big), p.grassRepeat, 0.95, 3, i, p.bump); c += l.color * a.x; n += l.normal * a.x; r += l.roughness * a.x; }
    if (a.z > 0.01) { Layer l = ground(p.earth, p.earthNormal, p.earthColor, p.earthRepeat, 0.92, 5, i, p.bump); c += l.color * a.z; n += l.normal * a.z; r += l.roughness * a.z; }
    if (a.w > 0.01) { Layer l = ground(p.snow, p.snowNormal, p.snowColor, p.snowRepeat, 0.55, 0.4, i, p.bump * 0.4); c += lerp(l.color, p.snowColor, 0.6) * a.w; n += l.normal * a.w; r += l.roughness * a.w; }
    if (a.y > 0.01) {
        float3 k = p.rockColor, m = i.normal; if (p.rock != NO_INDEX) k *= texTriplanar(p.rock, p.rockRepeat, i).rgb; else { const float layers = fbm(float2(w.y * 0.9 + big * 5, dot(w.xz, float2(0.05, 0.03))), 4); k *= 0.55 + 0.6 * layers + 0.35 * fbm(w * 0.6, 4); }
        if (p.rockNormal != NO_INDEX) m = normalize(i.normal + (texTriplanar(p.rockNormal, p.rockRepeat, i).xyz * 2 - 1).xzy * 0.7 * p.bump); else if (i.primary && i.pixelSize < 1) { const float e = max(0.03, i.pixelSize), h = fbm(w * 0.9, 4); m = normalize(i.normal + float3(h - fbm((w + float3(e, 0, 0)) * 0.9, 4), h - fbm((w + float3(0, e, 0)) * 0.9, 4), h - fbm((w + float3(0, 0, e)) * 0.9, 4)) / e * 0.45 * p.bump * saturate(1 - i.pixelSize)); }
        c += k * a.y; n += m * a.y; r += 0.85 * a.y;
    }
    s.baseColor = c * (0.8 + 0.4 * big); s.normal = normalize(n); s.roughness = r; s.metallic = 0;
}
