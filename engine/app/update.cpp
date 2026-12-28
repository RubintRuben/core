#include "app/update.h"
#include "app/project.h"
#include "base/file.h"
#include "base/json.h"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <miniz.h>
#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace core::update {
static const char* kSource = "https://api.github.com/repos/RubintRuben/core/releases/latest";
static struct Shared { std::mutex m; Status s; std::thread worker; Json files; hash_map<string, string> assets; vector<string> changed; ~Shared() { if (worker.joinable()) worker.detach(); } } u;
static void set(const std::function<void(Status&)>& f) { std::lock_guard l(u.m); f(u.s); }
static void fail(const string& e) { CORE_WARN("update: %s", e.c_str()); set([&](Status& s) { s.state = Stage::Failed; s.error = e; }); }
Status status() { std::lock_guard l(u.m); return u.s; }
static string root() { return engineDir(); } static string work() { return root() + "/update"; }
static void clear() { std::error_code e; std::filesystem::remove_all(widen(work()), e); }
bool installed() { static const bool yes = fs::exists(root() + "/installed.json"); return yes; }
bool newer(string_view a, string_view b) { auto part = [](string_view& v) { int n = 0; while (!v.empty() && isdigit(u8(v[0]))) n = n * 10 + (v[0] - '0'), v.remove_prefix(1); while (!v.empty() && !isdigit(u8(v[0]))) v.remove_prefix(1); return n; }; for (int i = 0; i < 4; i++) { const int x = part(a), y = part(b); if (x != y) return x > y; } return false; }

// The address may only be something else for a test on this computer
static string source() { char b[300]; const DWORD n = GetEnvironmentVariableA("CORE_UPDATE_URL", b, sizeof b); const string s = n && n < sizeof b ? string(b, n) : ""; return s.rfind("http://127.0.0.1:", 0) == 0 ? s : kSource; }
static bool get(const string& url, const std::function<bool(const u8*, u32, u64)>& sink, string& err) {
    std::wstring w = widen(url); URL_COMPONENTS c{sizeof c}; wchar_t host[256], path[4096]; c.lpszHostName = host; c.dwHostNameLength = 256; c.lpszUrlPath = path; c.dwUrlPathLength = 4096; if (!WinHttpCrackUrl(w.c_str(), 0, 0, &c)) { err = "bad address"; return false; }
    const bool tls = c.nScheme == INTERNET_SCHEME_HTTPS; if (!tls && wcscmp(host, L"127.0.0.1")) { err = "the address is not secure"; return false; } struct Handle { HINTERNET h; ~Handle() { if (h) WinHttpCloseHandle(h); } };
    Handle s{WinHttpOpen(L"CoreEngine", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)}; WinHttpSetTimeouts(s.h, 8000, 8000, 15000, 30000); Handle n{WinHttpConnect(s.h, host, c.nPort, 0)}; Handle r{WinHttpOpenRequest(n.h, L"GET", path, nullptr, nullptr, nullptr, tls ? WINHTTP_FLAG_SECURE : 0)};
    if (!r.h || !WinHttpSendRequest(r.h, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(r.h, nullptr)) { err = "no connection"; return false; } DWORD code = 0, z = 4; WinHttpQueryHeaders(r.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &z, nullptr); if (code != 200) { err = format("the server answers %u", unsigned(code)); return false; }
    wchar_t len[32]; z = sizeof len; u64 total = WinHttpQueryHeaders(r.h, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, len, &z, nullptr) ? wcstoull(len, nullptr, 10) : 0, got = 0; vector<u8> b(1 << 18);
    for (;;) { DWORD q = 0; if (!WinHttpReadData(r.h, b.data(), DWORD(b.size()), &q)) { err = "the connection broke"; return false; } if (!q) break; got += q; if (!sink(b.data(), q, total)) { err = "cannot write the download"; return false; } } if (total && got != total) { err = "the connection broke"; return false; } return true;
}
static bool getText(const string& url, string& out, string& err) { out.clear(); return get(url, [&](const u8* p, u32 n, u64) { out.append(reinterpret_cast<const char*>(p), n); return out.size() < 32u << 20; }, err); }
static string sha256(const void* p, size_t n) { u8 h[32]; if (n > 0xFFFFFFFFu || BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(p)), ULONG(n), h, 32)) return ""; string s; for (u8 x : h) s += format("%02x", x); return s; }
static string sha256(const string& file) { fs::MappedFile m; if (!m.open(file)) return ""; return sha256(m.data(), m.size()); }
static bool sane(const string& p) { return !p.empty() && p.find("..") == string::npos && p.find(':') == string::npos && p.find('\\') == string::npos && p[0] != '/'; } // stays inside the folder of the engine
static void launch(std::function<void()> f) { if (u.worker.joinable()) u.worker.join(); u.worker = std::thread(std::move(f)); }

void check() {
    if (!installed()) return; { const Stage s = status().state; if (s == Stage::Checking || s == Stage::Loading || s == Stage::Ready) return; } set([](Status& s) { s = {}; s.state = Stage::Checking; });
    launch([] {
        string t, err; if (!getText(source(), t, err)) return fail(err); const Json j = Json::parse(t, &err); if (!j.isObject()) return fail("the answer cannot be read"); hash_map<string, string> a; for (auto& x : j["assets"].items()) a[x["name"].str()] = x["browser_download_url"].str(); const string v = j["tag_name"].str(); const size_t digit = v.find_first_of("0123456789"); const string number = digit == string::npos ? "0" : v.substr(digit); const bool yes = newer(number, kEngineVersionString) && newer(number, Json::load(root() + "/installed.json")["version"].str("0")) && a.count("files.json") && a.count("update.zip") && a.count("CoreSetup.exe");
        std::lock_guard l(u.m); u.assets = a; u.s.version = number; u.s.notes = j["body"].str(); u.s.state = yes ? Stage::Available : Stage::None;
    });
}
void download() {
    { const Stage s = status().state; if (s != Stage::Available && s != Stage::Failed) return; } set([](Status& s) { s.state = Stage::Loading; s.progress = 0; s.error.clear(); });
    launch([] {
        string t, err; hash_map<string, string> a; { std::lock_guard l(u.m); a = u.assets; } if (!getText(a["files.json"], t, err)) return fail(err); const Json list = Json::parse(t, &err); const Json& f = list["files"]; if (!f.size()) return fail("the list of files cannot be read");
        vector<string> changed; bool big = false; for (size_t i = 0; i < f.size(); i++) { const string& p = f.keys()[i]; const Json& e = f.items()[i]; if (!sane(p)) return fail("bad file name " + p); const string here = root() + "/" + p; if (fs::exists(here) && fs::fileSize(here) == u64(e["size"].u()) && sha256(here) == e["sha256"].str()) continue; changed.push_back(p); big |= e["big"].b(); }
        clear(); fs::createDirectories(work()); const string pack = work() + "/pack"; FILE* o = _wfopen(widen(pack).c_str(), L"wb"); if (!o) return fail("cannot write to " + work()); u64 got = 0; // the installer holds everything, update.zip all but the libraries of NVIDIA, AMD and Microsoft that hardly ever change
        const bool ok = get(a[big ? "CoreSetup.exe" : "update.zip"], [&](const u8* p, u32 n, u64 total) { got += n; set([&](Status& s) { s.bytes = got; s.progress = total ? .95f * f32(f64(got) / f64(total)) : 0; }); return fwrite(p, 1, n, o) == n; }, err); fclose(o); if (!ok) return fail(err);
        string why; { fs::MappedFile m; if (!m.open(pack)) return fail("cannot read the download"); const u8* p = static_cast<const u8*>(m.data()); size_t n = m.size(); if (big) { u64 at = 0; if (n < 16 || memcmp(p + n - 8, "COREZIP1", 8)) return fail("the download is damaged"); memcpy(&at, p + n - 16, 8); if (at >= n - 16) return fail("the download is damaged"); p += at; n -= at + 16; }
            mz_zip_archive z{}; if (!mz_zip_reader_init_mem(&z, p, n, 0)) return fail("the download is damaged"); for (auto& c : changed) { size_t s = 0; const int i = mz_zip_reader_locate_file(&z, c.c_str(), nullptr, 0); void* d = i < 0 ? nullptr : mz_zip_reader_extract_to_heap(&z, mz_uint(i), &s, 0); if (!d || sha256(d, s) != f[c]["sha256"].str()) why = c + " is damaged"; else if (const string to = work() + "/new/" + c; !fs::createDirectories(fs::parent(to)) || !fs::writeFile(to, d, s)) why = "cannot write " + to; mz_free(d); if (!why.empty()) break; } mz_zip_reader_end(&z); }
        if (!why.empty()) return fail(why); std::lock_guard l(u.m); u.files = list; u.changed = changed; u.s.progress = 1; u.s.state = Stage::Ready; CORE_INFO("update %s: %zu files changed, %.1f MB downloaded", u.s.version.c_str(), changed.size(), f64(got) / 1048576);
    });
}
bool apply(const string& arguments, string& error) {
    if (status().state != Stage::Ready) { error = "no update is ready"; return false; } if (u.worker.joinable()) u.worker.join(); const string old = work() + "/old"; fs::createDirectories(old); struct Step { string from, to; }; vector<Step> done; // Windows lets programs that are running be renamed, so nothing has to wait until everything is closed
    auto move = [&](const string& a, const string& b) { fs::createDirectories(fs::parent(b)); if (!MoveFileExW(widen(a).c_str(), widen(b).c_str(), 0)) { error = "cannot replace " + a; return false; } done.push_back({a, b}); return true; }; bool ok = true; int n = 0;
    for (auto& c : u.changed) { const string to = root() + "/" + c; if (fs::exists(to)) ok = ok && move(to, old + "/" + std::to_string(n++)); ok = ok && move(work() + "/new/" + c, to); if (!ok) break; }
    if (const Json was = Json::load(root() + "/installed.json"); ok) for (auto& p : was["files"].keys()) if (sane(p) && !u.files["files"].has(p) && fs::exists(root() + "/" + p)) if (!move(root() + "/" + p, old + "/" + std::to_string(n++))) { ok = false; break; }
    if (ok && !u.files.save(root() + "/installed.json")) { ok = false; error = "cannot write installed.json"; } if (!ok) { for (size_t i = done.size(); i-- > 0;) MoveFileExW(widen(done[i].to).c_str(), widen(done[i].from).c_str(), 0); return false; }
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{}; std::wstring line = widen("\"" + root() + "/bin/CoreEditor.exe\" " + arguments); if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { error = "the update is in place, start the editor again"; return true; } CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return true;
}
void cleanUp() { if (!installed() || !fs::exists(work())) return; std::thread([] { for (int i = 0; i < 40 && fs::exists(work()); i++) { clear(); Sleep(500); } }).detach(); /* the old program needs a moment to end */ }
} // namespace core::update
