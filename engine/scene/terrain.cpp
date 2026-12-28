#include "scene/terrain.h"
#include "assets/assets.h"
#include "base/file.h"
#include "base/jobs.h"

namespace core {
f32 TerrainData::height(f32 x, f32 z) const { if (n < 2) return 0; f32 u = clamp((x / size + .5f) * f32(n - 1), 0.f, f32(n - 1) - .001f), v = clamp((z / size + .5f) * f32(n - 1), 0.f, f32(n - 1) - .001f); i32 i = i32(u), j = i32(v); const f32 a = u - f32(i), b = v - f32(j), h00 = at(i, j), h11 = at(i + 1, j + 1); /* the same two triangles as the mesh and the physics */ if (a > b) { const f32 h10 = at(i + 1, j); return h00 + (h10 - h00) * a + (h11 - h10) * b; } const f32 h01 = at(i, j + 1); return h00 + (h01 - h00) * b + (h11 - h01) * a; }
float3 TerrainData::normal(f32 x, f32 z) const { const f32 c = cell(); return normalize(float3(height(x - c, z) - height(x + c, z), 2 * c, height(x, z - c) - height(x, z + c))); }
f32 TerrainData::layer(u32 l, f32 x, f32 z) const { if (paint.empty()) return 0; i32 i = clamp(i32((x / size + .5f) * f32(n - 1) + .5f), 0, i32(n) - 1), j = clamp(i32((z / size + .5f) * f32(n - 1) + .5f), 0, i32(n) - 1); return paint[(size_t(j) * n + i) * 4 + l] / 255.f; }
void TerrainData::touched(i32 x0, i32 z0, i32 x1, i32 z1) { edits++; modified = true; const i32 b = i32(blocks()), k = kBlock; for (i32 z = clamp((z0 - 2) / k, 0, b - 1); z <= clamp((z1 + 2) / k, 0, b - 1); z++) for (i32 x = clamp((x0 - 2) / k, 0, b - 1); x <= clamp((x1 + 2) / k, 0, b - 1); x++) version[size_t(z) * b + x] = edits; }

namespace terrain {
static hash_map<string, std::shared_ptr<TerrainData>> s_all;
struct Header { char tag[4] = {'C', 'T', 'E', 'R'}; u32 version = 1, n = 0, flags = 0; f32 size = 0, lo = 0, hi = 0, pad = 0; };
static void setup(TerrainData& t) { t.version.assign(size_t(t.blocks()) * t.blocks(), 1); t.edits = max(t.edits + 1, 1u); for (auto& v : t.version) v = t.edits; if (t.paint.size() != size_t(t.n) * t.n * 4) t.paint.assign(size_t(t.n) * t.n * 4, 0); t.paintEdits++; }
struct Backup { std::shared_ptr<TerrainData> t; u32 edits, paintEdits; bool modified; vector<f32> h; vector<u8> paint; }; static vector<Backup> s_backup; static bool s_playing = false;
static bool read(TerrainData& t) {
    const string& path = t.path; if (path.empty()) { t.error = "no terrain file"; return false; } vector<u8> b; if (!fs::readFile(assets::sourcePath(path), b)) { t.error = "cannot read " + path; return false; }
    Header h; if (b.size() < sizeof h || (memcpy(&h, b.data(), sizeof h), memcmp(h.tag, "CTER", 4) != 0) || h.n < 65 || h.n > 16385 || b.size() < sizeof h + size_t(h.n) * h.n * 6) { t.error = path + " is not a terrain file"; return false; }
    t.n = h.n; t.size = h.size; const size_t k = size_t(h.n) * h.n; t.h.resize(k); const u16* s = reinterpret_cast<const u16*>(b.data() + sizeof h); for (size_t i = 0; i < k; i++) t.h[i] = h.lo + (h.hi - h.lo) * (f32(s[i]) / 65535.f); t.paint.assign(b.data() + sizeof h + k * 2, b.data() + sizeof h + k * 6); return true;
}
std::shared_ptr<TerrainData> get(string_view path) {
    auto& p = s_all[string(path)]; if (p) return p; p = std::make_shared<TerrainData>(); TerrainData& t = *p; t.path = path; if (!read(t)) { if (!path.empty()) CORE_ERROR("%s", t.error.c_str()); return p; } setup(t); if (s_playing) s_backup.push_back({p, t.edits, t.paintEdits, false, {}, {}}); return p;
}
void beginPlay() { s_playing = true; s_backup.clear(); for (auto& [k, t] : s_all) if (t && !t->h.empty()) { Backup b{t, t->edits, t->paintEdits, t->modified, {}, {}}; if (t->modified) b.h = t->h, b.paint = t->paint; s_backup.push_back(std::move(b)); } }
void endPlay() {
    s_playing = false;     for (auto& b : s_backup) { TerrainData& t = *b.t; if (t.edits == b.edits && t.paintEdits == b.paintEdits) continue; if (b.h.empty()) { const string p = t.path; const u32 e = t.edits, q = t.paintEdits; s_all.erase(p); auto f = get(p); t.h = f->h; t.paint = f->paint; t.edits = e; t.paintEdits = q; s_all[p] = b.t; } else t.h = b.h, t.paint = b.paint; t.edits++; for (auto& v : t.version) v = t.edits; t.paintEdits++; t.modified = b.modified; } s_backup.clear();
}
std::function<Json()> changes() {
    struct Edited { string path; u32 n; vector<f32> h, h0; vector<u8> p, p0; }; auto all = std::make_shared<vector<Edited>>(); for (auto& b : s_backup) if (TerrainData& t = *b.t; t.edits != b.edits || t.paintEdits != b.paintEdits) all->push_back({t.path, t.n, t.h, b.h, t.paint, b.paint});
    return [all] { Json r = Json::array(); for (auto& e : *all) {
        if (e.h0.empty()) { TerrainData f; f.path = e.path; if (!read(f) || f.h.size() != e.h.size()) continue; e.h0 = std::move(f.h); e.p0 = std::move(f.paint); } Json h = Json::array(), p = Json::array(); const u32 *a = reinterpret_cast<const u32*>(e.p.data()), *b = reinterpret_cast<const u32*>(e.p0.data()); // runs of samples in a row: [x, z, [change in mm or the four layers]]
        for (u32 z = 0; z < e.n; z++) for (int k = 0; k < 2; k++) { Json run; u32 gap = 0; const size_t o = size_t(z) * e.n; for (u32 x = 0; x <= e.n; x++) { const bool c = x < e.n && (k ? a[o + x] != b[o + x] : std::fabs(e.h[o + x] - e.h0[o + x]) > .0005f); if (c) { if (run.isNull()) { run = Json::array(); run.push(x); run.push(z); run.push(Json::array()); } else for (u32 g = gap; g > 0; g--) run.items()[2].push(k ? Json(b[o + x - g]) : Json(0)); gap = 0; run.items()[2].push(k ? Json(a[o + x]) : Json(i32(std::lround((e.h[o + x] - e.h0[o + x]) * 1000)))); } else if (!run.isNull() && (++gap > 4 || x == e.n)) { (k ? p : h).push(std::move(run)); run = {}; gap = 0; } } }
        Json j = Json::object(); j.set("path", e.path); if (h.size()) j.set("height", std::move(h)); if (p.size()) j.set("paint", std::move(p)); r.push(std::move(j)); } return r; };
}
void applyChanges(const Json& l) {
    for (auto& e : l.items()) { auto t = get(e["path"].str()); if (t->h.empty()) continue; const i32 n = i32(t->n); for (auto& r : e["height"].items()) { const i32 x = r[0].i(), z = r[1].i(); const auto& v = r[2].items(); if (x < 0 || z < 0 || z >= n || x + i32(v.size()) > n) continue; for (size_t i = 0; i < v.size(); i++) t->h[size_t(z) * n + x + i] += v[i].f() * .001f; t->touched(x, z, x + i32(v.size()) - 1, z); }
        if (e["paint"].size()) { for (auto& r : e["paint"].items()) { const i32 x = r[0].i(), z = r[1].i(); const auto& v = r[2].items(); if (x < 0 || z < 0 || z >= n || x + i32(v.size()) > n) continue; for (size_t i = 0; i < v.size(); i++) reinterpret_cast<u32*>(t->paint.data())[size_t(z) * n + x + i] = v[i].u(); } t->paintEdits++; } }
}
bool save(TerrainData& t) {
    if (t.h.empty()) return false; Header h; h.n = t.n; h.size = t.size; auto [lo, hi] = std::minmax_element(t.h.begin(), t.h.end()); h.lo = *lo; h.hi = max(*hi, *lo + .01f); vector<u8> b(sizeof h + t.h.size() * 6); memcpy(b.data(), &h, sizeof h); u16* s = reinterpret_cast<u16*>(b.data() + sizeof h); for (size_t i = 0; i < t.h.size(); i++) { s[i] = u16(clamp((t.h[i] - h.lo) / (h.hi - h.lo), 0.f, 1.f) * 65535 + .5f); t.h[i] = h.lo + (h.hi - h.lo) * (f32(s[i]) / 65535.f); /* the same as in the file */ } memcpy(b.data() + sizeof h + t.h.size() * 2, t.paint.data(), t.paint.size());
    const string f = assets::sourcePath(t.path); fs::createDirectories(fs::parent(f)); if (!fs::writeFile(f, b.data(), b.size())) return false; t.modified = false; return true;
}
void unload() { s_all.clear(); s_backup.clear(); }
vector<std::shared_ptr<TerrainData>> modified() { vector<std::shared_ptr<TerrainData>> v; for (auto& [k, t] : s_all) if (t && t->modified) v.push_back(t); return v; }

static u32 hash(i32 x, i32 y, u32 seed) { u32 h = u32(x) * 374761393u + u32(y) * 668265263u + seed * 2147483647u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
static f32 noise(f32 x, f32 y, u32 seed) { // gradient noise, -1..1
    const f32 fx = std::floor(x), fy = std::floor(y); const i32 i = i32(fx), j = i32(fy); const f32 a = x - fx, b = y - fy; auto g = [&](i32 p, i32 q, f32 dx, f32 dy) { const f32 r = f32(hash(p, q, seed) & 0xFFFF) * (2 * kPi / 65536); return std::cos(r) * dx + std::sin(r) * dy; };
    const f32 u = a * a * a * (a * (a * 6 - 15) + 10), v = b * b * b * (b * (b * 6 - 15) + 10); return 1.5f * lerp(lerp(g(i, j, a, b), g(i + 1, j, a - 1, b), u), lerp(g(i, j + 1, a, b - 1), g(i + 1, j + 1, a - 1, b - 1), u), v);
}
static f32 fbm(f32 x, f32 y, int o, u32 seed) { f32 s = 0, a = .5f; for (int i = 0; i < o; i++) { s += noise(x, y, seed + u32(i)) * a; a *= .5f; const f32 t = x * 1.6f - y * 1.2f; y = x * 1.2f + y * 1.6f; x = t; } return s; }
static f32 ridged(f32 x, f32 y, int o, u32 seed) { f32 s = 0, a = .5f, w = 1; for (int i = 0; i < o; i++) { f32 v = 1 - std::fabs(noise(x, y, seed + u32(i))); v *= v * w; w = clamp(v * 1.8f, 0.f, 1.f); s += v * a; a *= .5f; const f32 t = x * 1.6f - y * 1.2f; y = x * 1.2f + y * 1.6f; x = t; } return s; }

// Rain drops that carry soil down the slopes (after Hans Theobald Beyer). Drops of one stripe stay inside it, so the stripes run in parallel.
static void erode(TerrainData& t, f32 amount, u32 seed, vector<f32>& flow) {
    const i32 n = i32(t.n); const f32 inv = 1 / t.cell(); vector<f32>& h = t.h; for (f32& v : h) v *= inv; const u32 stripes = max(1u, t.blocks()); const u32 drops = u32(amount * .45f * f32(n) * f32(n) / f32(stripes));
    for (u32 pass = 0; pass < 2; pass++) jobs::parallelFor((stripes + 1) / 2, 1, [&](u32 si) {
        const u32 s = si * 2 + pass; if (s >= stripes) return; const i32 z0 = i32(s * TerrainData::kBlock), z1 = i32((s + 1) * TerrainData::kBlock), reach = 28; u32 r = hash(i32(s), 77, seed); auto rnd = [&] { r = r * 747796405u + 2891336453u; const u32 w = ((r >> ((r >> 28) + 4)) ^ r) * 277803737u; return f32((w >> 22) ^ w) / 4294967296.f; };
        for (u32 d = 0; d < drops; d++) {
            f32 x = 1 + rnd() * f32(n - 3), z = f32(z0) + rnd() * f32(z1 - z0), dx = 0, dz = 0, v = 1, water = 1, soil = 0; z = clamp(z, 1.f, f32(n - 3));
            for (int k = 0; k < 48; k++) {
                const i32 i = i32(x), j = i32(z); const f32 a = x - f32(i), b = z - f32(j); f32* p = &h[size_t(j) * n + i]; const f32 h00 = p[0], h10 = p[1], h01 = p[n], h11 = p[n + 1], gx = (h10 - h00) * (1 - b) + (h11 - h01) * b, gz = (h01 - h00) * (1 - a) + (h11 - h10) * a, y = lerp(lerp(h00, h10, a), lerp(h01, h11, a), b);
                dx = dx * .05f - gx * .95f; dz = dz * .05f - gz * .95f; const f32 l = std::sqrt(dx * dx + dz * dz); if (l < 1e-6f) break; dx /= l; dz /= l; const f32 nx = x + dx, nz = z + dz; if (nx < 1 || nz < 1 || nx >= f32(n - 2) || nz >= f32(n - 2) || nz < f32(z0 - reach) || nz > f32(z1 + reach)) break;
                const i32 i2 = i32(nx), j2 = i32(nz); const f32 a2 = nx - f32(i2), b2 = nz - f32(j2); const f32* q = &h[size_t(j2) * n + i2]; const f32 dy = lerp(lerp(q[0], q[1], a2), lerp(q[n], q[n + 1], a2), b2) - y, cap = max(-dy, .01f) * v * water * 4; flow[size_t(j) * n + i] += water;
                if (soil > cap || dy > 0) { const f32 put = dy > 0 ? min(dy, soil) : (soil - cap) * .3f; soil -= put; p[0] += put * (1 - a) * (1 - b); p[1] += put * a * (1 - b); p[n] += put * (1 - a) * b; p[n + 1] += put * a * b; }
                else { const f32 take = min((cap - soil) * .3f, -dy); soil += take; for (i32 oz = -1; oz <= 2; oz++) for (i32 ox = -1; ox <= 2; ox++) { const i32 px = clamp(i + ox, 0, n - 1), pz = clamp(j + oz, 0, n - 1); const f32 ex = f32(px) - x, ez = f32(pz) - z, w = max(0.f, 2 - std::sqrt(ex * ex + ez * ez)); h[size_t(pz) * n + px] -= take * w / 8.4f; } }
                v = std::sqrt(max(v * v - dy * 4, 0.f)); water *= .985f; x = nx; z = nz;
            }
        } });
    // Loose material slides: no single samples sticking out, no slopes steeper than rock can hold
    for (int k = 0; k < 6; k++) { static vector<f32> src; src = h; jobs::parallelFor(u32(n), 8, [&](u32 j) { for (i32 i = 0; i < n; i++) { const i32 z = i32(j); auto s = [&](i32 x, i32 y) { return src[size_t(clamp(y, 0, n - 1)) * n + clamp(x, 0, n - 1)]; }; const f32 a = s(i - 1, z), b = s(i + 1, z), c = s(i, z - 1), d = s(i, z + 1), m = (a + b + c + d) * .25f, q = s(i, z), curve = q - m, keep = .12f + .1f * std::fabs(b - a) + .1f * std::fabs(d - c); h[size_t(z) * n + i] = std::fabs(curve) > keep ? m + (curve > 0 ? keep : -keep) : q - curve * .15f; } }); }
    for (f32& v : h) v /= inv;
}
std::shared_ptr<TerrainData> generate(string_view path, const Json& o, string& error) {
    const u32 want = o["samples"].u(1025), blocks = clamp((want + TerrainData::kBlock / 2) / TerrainData::kBlock, 1u, 128u); const string style = toLower(o["style"].str("mountains")), image = o["heightmap"].str(); const u32 seed = o["seed"].u(1); const f32 size = o["size"].f(1000), height = o["height"].f(200), scale = max(o["scale"].f(1), .01f);
    if (path.empty() || fs::extension(path) != ".terrain") { error = "the path has to end with .terrain"; return nullptr; } if (size <= 0) { error = "size has to be above 0"; return nullptr; } static const char* styles[] = {"flat", "hills", "mountains", "dunes", "islands", "canyon"}; if (image.empty() && std::none_of(std::begin(styles), std::end(styles), [&](const char* s) { return style == s; })) { error = "style is one of flat, hills, mountains, dunes, islands, canyon"; return nullptr; }
    auto p = std::make_shared<TerrainData>(); TerrainData& t = *p; t.path = path; t.n = blocks * TerrainData::kBlock + 1; t.size = size; t.h.resize(size_t(t.n) * t.n); const f32 cell = t.cell(); u32 iw = 0, ih = 0; vector<f32> img; if (!image.empty() && !loadHeights(assets::sourcePath(image), iw, ih, img, error)) return nullptr; auto sample = [&](f32 u, f32 v) { const f32 x = u * f32(iw - 1), y = v * f32(ih - 1); const u32 i = min(u32(x), iw - 1), j = min(u32(y), ih - 1), i2 = min(i + 1, iw - 1), j2 = min(j + 1, ih - 1); return lerp(lerp(img[size_t(j) * iw + i], img[size_t(j) * iw + i2], x - f32(i)), lerp(img[size_t(j2) * iw + i], img[size_t(j2) * iw + i2], x - f32(i)), y - f32(j)); };
    jobs::parallelFor(t.n, 4, [&](u32 j) { for (u32 i = 0; i < t.n; i++) {
        const f32 u = f32(i) / f32(t.n - 1), v = f32(j) / f32(t.n - 1); f32 y = 0; if (!image.empty()) y = sample(u, v); else {
            const f32 x = (f32(i) * cell) / (700 * scale), z = (f32(j) * cell) / (700 * scale), wx = x + .35f * fbm(x * 1.7f + 5, z * 1.7f, 4, seed + 50), wz = z + .35f * fbm(x * 1.7f, z * 1.7f + 9, 4, seed + 60), e = min(min(u, 1 - u), min(v, 1 - v)) * 2;
            if (style == "hills") y = .5f + .55f * fbm(wx * 1.5f, wz * 1.5f, 8, seed); else if (style == "mountains") { const f32 big = clamp(.5f + .9f * fbm(x * .8f, z * .8f, 3, seed + 20), 0.f, 1.f); y = lerp(.12f + .12f * fbm(wx * 2, wz * 2, 7, seed + 7), ridged(wx * 1.6f, wz * 1.6f, 9, seed), big * big * (3 - 2 * big)); }
            else if (style == "dunes") { const f32 d = noise(x * 1.5f, z * 1.5f, seed) * 1.2f, k = x * 9 + d * 4, w = k - std::floor(k), saw = w < .75f ? w / .75f : (1 - w) / .25f; y = .35f + .25f * fbm(x * 2, z * 2, 3, seed + 3) + .3f * saw * saw * (3 - 2 * saw) * (.6f + .4f * noise(x * 3, z * 3, seed + 4)); }
            else if (style == "islands") { const f32 r = .5f + .8f * fbm(wx * 1.8f, wz * 1.8f, 9, seed); const f32 k = r * clamp(e * 3, 0.f, 1.f) - .56f; y = k > 0 ? k * 2 * (.4f + k * 2.2f) : k * .8f; } /* the sea level is height 0 */ else if (style == "canyon") { f32 q = clamp(std::fabs(noise(wx * 1.1f, wz * 1.1f, seed)) * 2.6f, 0.f, 1.f); q = std::floor(q * 5) / 5 + std::pow(q * 5 - std::floor(q * 5), 5.f) / 5; y = q * .85f + .1f * fbm(wx * 5, wz * 5, 6, seed + 2) + .05f; } }
        t.h[size_t(j) * t.n + i] = y * height; } });
    vector<f32> flow(t.h.size()); const f32 er = o["erosion"].f(image.empty() && style != "flat" && style != "dunes" ? 1.f : 0.f); if (er > 0) erode(t, min(er, 10.f), seed, flow); t.paint.assign(t.h.size() * 4, 0); if (er > 0) for (size_t i = 0; i < flow.size(); i++) t.paint[i * 4 + 2] = u8(clamp((flow[i] / er - 14) * 3, 0.f, 200.f)); // earth where the water runs
    if (auto old = s_all.find(string(path)); old != s_all.end() && old->second) t.edits = old->second->edits, t.paintEdits = old->second->paintEdits; setup(t); s_all[string(path)] = p; if (!save(t)) { error = "cannot write " + string(path); return nullptr; } return p;
}
static f32 falloffAt(f32 d, f32 radius, f32 falloff) { if (d >= radius) return 0; const f32 inner = radius * (1 - clamp(falloff, 0.f, 1.f)); if (d <= inner) return 1; const f32 k = (radius - d) / (radius - inner); return k * k * (3 - 2 * k); }
template <class F> static void brush(TerrainData& t, f32 x, f32 z, f32 radius, F&& f) { const f32 c = t.cell(), u = (x / t.size + .5f) * f32(t.n - 1), v = (z / t.size + .5f) * f32(t.n - 1), r = radius / c; for (i32 j = max(0, i32(v - r)); j <= min(i32(t.n) - 1, i32(v + r) + 1); j++) for (i32 i = max(0, i32(u - r)); i <= min(i32(t.n) - 1, i32(u + r) + 1); i++) f(i, j, std::sqrt((f32(i) - u) * (f32(i) - u) + (f32(j) - v) * (f32(j) - v)) * c); }
bool sculpt(TerrainData& t, string_view mode, f32 x, f32 z, f32 radius, f32 strength, f32 falloff) {
    if (t.h.empty() || radius <= 0) return false; const f32 mid = t.height(x, z); vector<f32> old; if (mode == "smooth") old = t.h; else if (mode == "lower") { mode = "raise"; strength = -strength; } else if (mode != "raise" && mode != "flatten" && mode != "set" && mode != "noise") { CORE_WARN("terrain::sculpt: raise, lower, flatten, set, smooth or noise, not '%s'", string(mode).c_str()); return false; }
    brush(t, x, z, radius, [&](i32 i, i32 j, f32 d) { const f32 w = falloffAt(d, radius, falloff); if (w <= 0) return; f32& h = t.h[size_t(j) * t.n + i]; if (mode == "raise") h += strength * w; else if (mode == "set") h = lerp(h, strength, w); else if (mode == "flatten") h = lerp(h, mid, w * clamp(strength, 0.f, 1.f)); else if (mode == "noise") h += strength * w * fbm(f32(i) * .11f, f32(j) * .11f, 5, 9);
        else { f32 s = 0, n = 0; for (i32 b = -2; b <= 2; b++) for (i32 a = -2; a <= 2; a++) { const i32 p = clamp(i + a, 0, i32(t.n) - 1), q = clamp(j + b, 0, i32(t.n) - 1); s += old[size_t(q) * t.n + p]; n++; } h = lerp(h, s / n, w * clamp(strength, 0.f, 1.f)); } });
    const f32 k = f32(t.n - 1) / t.size; t.touched(i32((x - radius + t.size / 2) * k) - 1, i32((z - radius + t.size / 2) * k) - 1, i32((x + radius + t.size / 2) * k) + 1, i32((z + radius + t.size / 2) * k) + 1); return true;
}
void paint(TerrainData& t, u32 layer, f32 x, f32 z, f32 radius, f32 strength, f32 falloff) {
    if (t.paint.empty() || layer > 3) return; brush(t, x, z, radius, [&](i32 i, i32 j, f32 d) { const f32 w = falloffAt(d, radius, falloff) * strength; if (w == 0) return; u8* p = &t.paint[(size_t(j) * t.n + i) * 4]; f32 v[4], sum = 0; for (int k = 0; k < 4; k++) v[k] = p[k] / 255.f; v[layer] = clamp(v[layer] + w, 0.f, 1.f); for (int k = 0; k < 4; k++) if (u32(k) != layer) sum += v[k]; const f32 rest = sum > 0 ? min(1.f, (1 - v[layer]) / sum) : 1; for (int k = 0; k < 4; k++) p[k] = u8(clamp(v[k] * (u32(k) == layer ? 1 : rest), 0.f, 1.f) * 255 + .5f); }); t.paintEdits++; t.modified = true;
}
static u32 mix(u32 a, u32 b, u32 c) { u32 h = a * 374761393u + b * 668265263u + c * 1274126177u; h = (h ^ (h >> 13)) * 1103515245u; return h ^ (h >> 16); }
static f32 unit(u32& s) { s = s * 747796405u + 2891336453u; const u32 w = ((s >> ((s >> 28) + 4)) ^ s) * 277803737u; return f32((w >> 22) ^ w) / 4294967296.f; }
static f32 patch(f32 x, f32 z, u32 seed) { const f32 fx = std::floor(x), fz = std::floor(z), a = x - fx, b = z - fz, u = a * a * (3 - 2 * a), v = b * b * (3 - 2 * b); auto g = [&](i32 i, i32 j) { return f32(mix(u32(i32(fx) + i), u32(i32(fz) + j), seed) & 0xFFFF) / 65535.f; }; return lerp(lerp(g(0, 0), g(1, 0), u), lerp(g(0, 1), g(1, 1), u), v); }
void scatter(const Foliage& f, const TerrainData& t, float3 base, u32 variants, float2 lo, float2 hi, vector<PlantSpot>& out) {
    const f32 gap = 1 / std::sqrt(clamp(f.density, .00001f, 100.f)), cs = max(f.clusterSize, .1f); const u32 seed = u32(f.seed) * 7919u + 13; const i32 i0 = i32(std::ceil(lo.x / gap)), i1 = i32(std::ceil(hi.x / gap)), j0 = i32(std::ceil(lo.y / gap)), j1 = i32(std::ceil(hi.y / gap)); const f32 slopeLo = std::cos(radians(clamp(f.slope.y, 0.f, 90.f))), slopeHi = std::cos(radians(clamp(f.slope.x, 0.f, 90.f)));
    for (i32 j = j0; j < j1; j++) for (i32 i = i0; i < i1; i++) {
        u32 s = mix(u32(i), u32(j), seed); const f32 x = (f32(i) + unit(s)) * gap, z = (f32(j) + unit(s)) * gap, keep = unit(s); if (std::fabs(x) > t.size * .5f || std::fabs(z) > t.size * .5f) continue; if (f.cluster > 0 && patch(x / cs, z / cs, seed + 5) * .7f + patch(x / cs * 3.1f, z / cs * 3.1f, seed + 6) * .3f < f.cluster * .8f + keep * .12f) continue;
        const f32 y = t.height(x, z); if (y + base.y < f.height.x || y + base.y > f.height.y) continue; const float3 n = t.normal(x, z); if (n.y < slopeLo || n.y > slopeHi + 1e-4f) continue; if (f.layer >= 0 ? t.layer(u32(f.layer), x, z) < .3f + keep * .4f : f.avoidPaint && 1 - max(t.layer(1, x, z), max(t.layer(2, x, z), t.layer(3, x, z))) < keep * .8f + .2f) continue;
        PlantSpot p; p.variant = u32(unit(s) * f32(variants)) % max(variants, 1u); p.scale = lerp(f.scale.x, f.scale.y, unit(s)); p.turn = unit(s) * 2 * kPi; p.up = normalize(lerp(float3(0, 1, 0), n, clamp(f.align, 0.f, 1.f))); p.position = base + float3(x, y - f.sink * p.scale, z); p.fade = u8(unit(s) * 255); p.phase = u8(unit(s) * 255); out.push_back(p);
    }
}
bool height(World& w, float3 p, f32& y, float3* normal) { bool hit = false; w.each<Terrain>([&](Entity e, Terrain& c) { if (hit) return; auto t = get(c.data.path); if (t->h.empty()) return; const float3 q = p - w.position(e); if (std::fabs(q.x) > t->size / 2 || std::fabs(q.z) > t->size / 2) return; y = t->height(q.x, q.z) + w.position(e).y; if (normal) *normal = t->normal(q.x, q.z); hit = true; }); return hit; }
} // namespace terrain
} // namespace core
