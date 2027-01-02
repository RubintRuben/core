// Shader library: DXC compilation in parallel, include tracking, on-disk DXIL cache, hot reload.
#include "rhi/rhi_internal.h"
#include "base/file.h"
#include <dxcapi.h>
#include <map>
#include <thread>
#include <atomic>
#include <filesystem>

namespace core::rhi {
struct StageDesc { string entry, profile; };
struct Pipeline {
    string file; vector<StageDesc> stages; vector<string> defines; bool compute = true; MeshPipelineDesc gfx; u64 key = 0; string project; /* the file that stood for project/custom.hlsl, empty when it is not used */
    ComPtr<ID3D12PipelineState> pso; vector<std::pair<string, u64>> deps; /* path + mtime at compile time */ u32 used = 0; /* how often it was asked for since the last reload */
};
namespace {
struct Library {
    std::mutex mutex; vector<std::unique_ptr<Pipeline>> pipelines; hash_map<u64, Pipeline*> byKey; HMODULE dxcDll = nullptr; DxcCreateInstanceProc create = nullptr; string error;
    std::thread worker; std::atomic<bool> workerDone{false}; std::atomic<u32> built{0}; vector<std::pair<Pipeline*, std::unique_ptr<Pipeline>>> work; std::unique_ptr<std::atomic<bool>[]> ready; /* one for each of them */ u32 swapped = 0; string project; std::mutex projectMutex;
} lib;
string projectFile() { std::lock_guard l(lib.projectMutex); return lib.project.empty() ? fs::join(g.desc.shaderDir, "include/custom_none.hlsl") : lib.project; }
string sourceFile(const string& f) { return fs::absolute(f.size() > 1 && f[1] == ':' ? f : fs::join(g.desc.shaderDir, f)); }
constexpr const char* kProjectInclude = "project/custom.hlsl";

struct Includer : IDxcIncludeHandler { // records dependencies
    ComPtr<IDxcUtils> utils; vector<string> deps; ULONG STDMETHODCALLTYPE AddRef() override { return 1; } ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR name, IDxcBlob** out) override {
        string p = fs::normalize(narrow(name)); if (p.size() >= 19 && p.compare(p.size() - 19, 19, kProjectInclude) == 0) p = projectFile(); p = fs::absolute(p); vector<u8> data;
        if (!fs::readFile(p, data)) return E_FAIL;
        if (std::find(deps.begin(), deps.end(), p) == deps.end()) deps.push_back(p);
        ComPtr<IDxcBlobEncoding> b; HRESULT hr = utils->CreateBlob(data.data(), u32(data.size()), DXC_CP_UTF8, &b); *out = b.Detach(); return hr;
    }
};
// Expands includes textually to hash a shader without running the compiler
void hashFile(const string& path, u64& h, vector<string>& seen) {
    if (std::find(seen.begin(), seen.end(), path) != seen.end()) return;
    seen.push_back(path); string t; if (!fs::readText(path, t)) return;
    h = hashCombine(h, hashString(t));
    for (size_t at = 0; (at = t.find("#include \"", at)) != string::npos;) { at += 10; size_t e = t.find('"', at); if (e == string::npos) break; string inc = t.substr(at, e - at), beside = fs::absolute(fs::join(fs::parent(path), inc)); hashFile(inc == kProjectInclude ? fs::absolute(projectFile()) : inc.size() > 1 && inc[1] != ':' && fs::exists(beside) ? beside : sourceFile(inc), h, seen); at = e; }
}
u64 shippedKey(const Pipeline& p, const StageDesc& s) { u64 h = hashString(p.file + "|" + s.entry + "|" + s.profile); for (auto& d : p.defines) h = hashCombine(h, hashString(d)); return h; } // name in packaged games, independent of the source
// Every change of a shader leaves a file behind. What is used gets today's date, and at the end everything goes that nobody has needed for two weeks; a second at most, the rest next time.
void usedNow(const string& file) { std::error_code e; const std::filesystem::path p(widen(file)); const auto now = std::filesystem::file_time_type::clock::now(), t = std::filesystem::last_write_time(p, e); if (!e && now - t > std::chrono::hours(24)) std::filesystem::last_write_time(p, now, e); }
void sweepCache() {
    std::error_code e; const f64 start = timeSeconds(); const auto old = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 14); vector<std::filesystem::path> gone;
    for (std::filesystem::directory_iterator i(std::filesystem::path(widen(g.desc.shaderCacheDir)), e), end; !e && i != end; i.increment(e)) { std::error_code x; if (i->path().extension() == L".dxil" && i->last_write_time(x) < old && !x) gone.push_back(i->path()); }
    for (auto& p : gone) { if (timeSeconds() - start > 1) break; std::error_code x; std::filesystem::remove(p, x); }
}
bool compileStage(const Pipeline& p, const StageDesc& s, u64 srcHash, vector<u8>& dxil, string& err) {
    u64 h = hashCombine(srcHash, hashString(s.entry + s.profile)); for (auto& d : p.defines) h = hashCombine(h, hashString(d));
    string cache = fs::join(g.desc.shaderCacheDir, format("%016llx.dxil", g.desc.allowCompile ? h : shippedKey(p, s)));
    if (fs::readFile(cache, dxil) && !dxil.empty()) { if (g.desc.allowCompile) usedNow(cache); return true; }
    if (!lib.create) { err = "shader is not in the cache and dxcompiler.dll is not available: " + p.file; return false; }
    ComPtr<IDxcCompiler3> comp; ComPtr<IDxcUtils> utils; lib.create(CLSID_DxcCompiler, IID_PPV_ARGS(&comp)); lib.create(CLSID_DxcUtils, IID_PPV_ARGS(&utils));
    string path = sourceFile(p.file), src; if (!fs::readText(path, src)) { err = "cannot read " + path; return false; }
    vector<std::wstring> a = {widen(path), L"-E", widen(s.entry), L"-T", widen(s.profile), L"-HV", L"2021", L"-O3", L"-I", widen(g.desc.shaderDir), L"-enable-16bit-types", L"-all-resources-bound", L"-Qstrip_debug", L"-Qstrip_reflect", L"-no-warnings"};
    for (auto& d : p.defines) { a.push_back(L"-D"); a.push_back(widen(d)); }
    vector<LPCWSTR> args; for (auto& w : a) args.push_back(w.c_str());
    DxcBuffer buf{src.data(), src.size(), DXC_CP_UTF8}; Includer inc; inc.utils = utils; ComPtr<IDxcResult> res;
    if (FAILED(comp->Compile(&buf, args.data(), u32(args.size()), &inc, IID_PPV_ARGS(&res)))) { err = "DXC invocation failed"; return false; }
    HRESULT st; res->GetStatus(&st);
    if (FAILED(st)) { ComPtr<IDxcBlobUtf8> e; res->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&e), nullptr); err = e ? string(e->GetStringPointer(), e->GetStringLength()) : "unknown shader error"; return false; }
    ComPtr<IDxcBlob> o; res->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&o), nullptr);
    dxil.assign(static_cast<u8*>(o->GetBufferPointer()), static_cast<u8*>(o->GetBufferPointer()) + o->GetBufferSize());
    fs::writeFile(cache, dxil.data(), dxil.size()); return true;
}
template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE T, class V> struct alignas(void*) Sub { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = T; V v{}; };
bool build(Pipeline& p, string& err) {
    u64 h = kEngineVersion; vector<string> files; if (g.desc.allowCompile) hashFile(sourceFile(p.file), h, files);
    vector<vector<u8>> code(p.stages.size());
    vector<std::pair<string, u64>> deps; for (auto& f : files) deps.push_back({f, fs::modifiedTime(f)});
    p.project.clear(); if (string q = fs::absolute(projectFile()); std::find(files.begin(), files.end(), q) != files.end()) p.project = q; p.deps = std::move(deps); // also on failure, so that saving a fix triggers another attempt
    for (size_t i = 0; i < p.stages.size(); i++) if (!compileStage(p, p.stages[i], h, code[i], err)) return false;
    ComPtr<ID3D12PipelineState> pso; HRESULT hr;
    if (p.compute) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC d{}; d.pRootSignature = g.root.Get(); d.CS = {code[0].data(), code[0].size()}; hr = g.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&pso));
    } else {
        struct { Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature*> root; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE> ms; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE> vs; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE> ps;
            Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, D3D12_RASTERIZER_DESC> raster; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, D3D12_BLEND_DESC> blend; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC> depth;
            Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY> rtv; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, DXGI_FORMAT> dsv; Sub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE> topo; } s;
        s.root.v = g.root.Get();
        for (size_t i = 0; i < p.stages.size(); i++) { D3D12_SHADER_BYTECODE b{code[i].data(), code[i].size()}; char k = p.stages[i].profile[0]; (k == 'm' ? s.ms.v : k == 'v' ? s.vs.v : s.ps.v) = b; }
        s.raster.v.FillMode = D3D12_FILL_MODE_SOLID; s.raster.v.CullMode = p.gfx.cull; s.raster.v.FrontCounterClockwise = TRUE; s.raster.v.DepthClipEnable = TRUE;
        for (u32 i = 0; i < p.gfx.rtv.size(); i++) { auto& b = s.blend.v.RenderTarget[i]; b.RenderTargetWriteMask = 15; if (p.gfx.blend) { b.BlendEnable = TRUE; b.SrcBlend = D3D12_BLEND_ONE; b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD; b.SrcBlendAlpha = D3D12_BLEND_ONE; b.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; } s.rtv.v.RTFormats[i] = p.gfx.rtv[i]; }
        s.rtv.v.NumRenderTargets = u32(p.gfx.rtv.size());
        s.depth.v.DepthEnable = p.gfx.dsv != DXGI_FORMAT_UNKNOWN; s.depth.v.DepthWriteMask = p.gfx.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO; s.depth.v.DepthFunc = p.gfx.depthFunc; s.dsv.v = p.gfx.dsv;
        s.topo.v = p.gfx.lines ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        // MS and VS are mutually exclusive: hide the unused one by turning it into a second (identical) pixel shader slot is not legal, so build two layouts
        if (p.stages[0].profile[0] == 'm') s.vs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, s.vs.v = {}; else s.ms.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS, s.ms.v = {};
        D3D12_PIPELINE_STATE_STREAM_DESC sd{sizeof s, &s}; hr = g.device->CreatePipelineState(&sd, IID_PPV_ARGS(&pso));
    }
    if (FAILED(hr)) { err = format("pipeline creation failed for %s (0x%08X)", p.file.c_str(), unsigned(hr)); return false; }
    pso->SetName(widen(p.file + ":" + p.stages[0].entry).c_str());
    p.pso = pso; return true;
}
Pipeline* add(std::unique_ptr<Pipeline> p) {
    p->key = hashString(p->file); for (auto& s : p->stages) p->key = hashCombine(p->key, hashString(s.entry + s.profile)); for (auto& d : p->defines) p->key = hashCombine(p->key, hashString(d));
    if (!p->compute) { p->key = hashCombine(p->key, u64(p->gfx.cull) | u64(p->gfx.depthWrite) << 8 | u64(p->gfx.depthFunc) << 16 | u64(p->gfx.blend) << 24 | u64(p->gfx.dsv) << 32); for (auto f : p->gfx.rtv) p->key = hashCombine(p->key, f); }
    std::lock_guard l(lib.mutex); if (auto it = lib.byKey.find(p->key); it != lib.byKey.end()) return it->second;
    Pipeline* r = p.get(); lib.byKey[p->key] = r; lib.pipelines.push_back(std::move(p)); return r;
}
} // namespace

void initShaders() {
    if (g.desc.allowCompile) {
        lib.dxcDll = LoadLibraryW(L"dxcompiler.dll");
        if (lib.dxcDll) lib.create = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(lib.dxcDll, "DxcCreateInstance"));
    }
    fs::createDirectories(g.desc.shaderCacheDir);
}
void shutdownShaders() { if (lib.worker.joinable()) lib.worker.join(); if (g.desc.allowCompile) sweepCache(); lib.work.clear(); lib.pipelines.clear(); lib.byKey.clear(); }
Pipeline* computePipeline(const char* file, const char* entry, vector<string> defines) { auto p = std::make_unique<Pipeline>(); p->file = file; p->stages = {{entry, "cs_6_6"}}; p->defines = std::move(defines); return add(std::move(p)); }
Pipeline* graphicsPipeline(const MeshPipelineDesc& d) {
    auto p = std::make_unique<Pipeline>(); p->file = d.file; p->compute = false; p->gfx = d; p->defines = d.defines;
    p->stages.push_back(d.vs ? StageDesc{d.vs, "vs_6_6"} : StageDesc{d.ms, "ms_6_6"}); if (d.ps) p->stages.push_back({d.ps, "ps_6_6"});
    return add(std::move(p));
}
static u32 buildMany(vector<Pipeline*>& todo, std::atomic<bool>* ready = nullptr) {
    std::mutex m; string errors; u32 failed = 0;
    jobs::parallelFor(u32(todo.size()), 1, [&](u32 i) { string e; const bool good = build(*todo[i], e); lib.built++; if (ready) ready[i].store(true, std::memory_order_release); if (!good) { std::lock_guard l(m); failed++; if (errors.find(e) == string::npos) errors += e + "\n"; } });
    lib.error = errors; if (failed) CORE_ERROR("shader errors:\n%s", errors.c_str());
    return failed;
}
bool compilePipelines() {
    vector<Pipeline*> todo; for (auto& p : lib.pipelines) if (!p->pso) todo.push_back(p.get());
    if (todo.empty()) return true;
    f64 t = timeSeconds(); u32 f = buildMany(todo); CORE_INFO("%zu pipelines ready in %.2f s", todo.size() - f, timeSeconds() - t); return f == 0;
}
// Copies are built on a thread of their own, those of the picture first, and each is swapped in between two frames as soon as it is ready: the picture never stops and changes long before the last one is done
static bool collect(u32& done) {
    done = 0; if (!lib.worker.joinable()) return true; const bool all = lib.workerDone; if (all) lib.worker.join();
    for (size_t i = 0; i < lib.work.size(); i++) { auto& [p, n] = lib.work[i]; if (!n || !lib.ready[i].load(std::memory_order_acquire)) continue; p->deps = std::move(n->deps); p->project = n->project; if (n->pso) { if (p->pso) deferRelease(p->pso); p->pso = std::move(n->pso); lib.swapped++; } n.reset(); }
    if (all) { done = lib.swapped; lib.swapped = 0; lib.work.clear(); } return all;
}
u32 shadersCompiling(f32* part) { if (part) *part = lib.work.empty() ? 1.f : f32(lib.built) / f32(lib.work.size()); return lib.worker.joinable() ? u32(lib.work.size()) : 0; }
u32 reloadChangedShaders(bool look) {
    u32 done = 0; if (!lib.create || !collect(done) || !look) return done; hash_map<string, u64> times; const string project = fs::absolute(projectFile());
    for (auto& p : lib.pipelines) { bool stale = !p->project.empty() && p->project != project; for (auto& [f, t] : p->deps) { auto it = times.find(f); if (it == times.end()) it = times.emplace(f, fs::modifiedTime(f)).first; if (it->second != t) { stale = true; break; } } if (stale && p->pso) { auto n = std::make_unique<Pipeline>(*p); n->pso.Reset(); lib.work.push_back({p.get(), std::move(n)}); } }
    if (lib.work.empty()) return done; std::stable_sort(lib.work.begin(), lib.work.end(), [](auto& a, auto& b) { return a.first->used > b.first->used; }); for (auto& p : lib.pipelines) p->used = 0;
    lib.ready = std::make_unique<std::atomic<bool>[]>(lib.work.size()); lib.workerDone = false; lib.built = 0;
    lib.worker = std::thread([] { f64 t = timeSeconds(); vector<Pipeline*> todo; for (auto& w : lib.work) todo.push_back(w.second.get()); u32 failed = buildMany(todo, lib.ready.get()); CORE_INFO("reloaded %zu pipelines in %.2f s%s", todo.size() - failed, timeSeconds() - t, failed ? " (with errors, old versions kept)" : ""); lib.workerDone = true; }); return done;
}
void setProjectShaders(const string& file) { std::lock_guard l(lib.projectMutex); lib.project = file; }
bool checkShader(const string& file, const char* entry, string& error) { Pipeline p; p.file = file; StageDesc s{entry, "cs_6_6"}; u64 h = kEngineVersion; vector<string> files; hashFile(sourceFile(file), h, files); vector<u8> code; return compileStage(p, s, h, code, error); }
string shaderDir() { return g.desc.shaderDir; }
const string& lastShaderError() { return lib.error; }
ID3D12PipelineState* pso(Pipeline* p) { p->used++; if (!p->pso) { string e; CORE_CHECK(build(*p, e), "%s", e.c_str()); } return p->pso.Get(); }
bool exportShaders(const string& dir) { // copies the compiled code of every pipeline for a packaged game
    if (lib.worker.joinable()) { lib.worker.join(); lib.workerDone = false; for (auto& [p, n] : lib.work) { if (!n) continue; p->deps = std::move(n->deps); p->project = n->project; if (n->pso) p->pso = n->pso; } lib.work.clear(); } fs::createDirectories(dir); for (auto& p : lib.pipelines) { u64 h = kEngineVersion; vector<string> files; hashFile(sourceFile(p->file), h, files); for (auto& s : p->stages) { vector<u8> code; string err; if (!compileStage(*p, s, h, code, err)) { CORE_ERROR("%s", err.c_str()); return false; } if (!fs::writeFile(fs::join(dir, format("%016llx.dxil", shippedKey(*p, s))), code.data(), code.size())) return false; } } return true;
}
} // namespace core::rhi
