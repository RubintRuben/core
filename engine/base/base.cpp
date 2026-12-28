#include "base/base.h"
#include <deque>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <windows.h>

namespace core {
bool g_headless = false;

f64 timeSeconds() {
    static const auto s = [] { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return std::pair<f64, i64>(1.0 / f64(f.QuadPart), t.QuadPart); }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return f64(t.QuadPart - s.second) * s.first;
}

static std::mutex s_logMutex;
static vector<LogEntry> s_log;
static u64 s_logVersion = 1;
static FILE* s_logFile = nullptr;

static string vformat(const char* fmt, va_list args) {
    char buf[1024];
    va_list copy; va_copy(copy, args);
    int n = vsnprintf(buf, sizeof buf, fmt, copy);
    va_end(copy);
    if (n < 0) return {};
    if (n < int(sizeof buf)) return string(buf, size_t(n));
    string s(size_t(n), '\0');
    vsnprintf(s.data(), size_t(n) + 1, fmt, args);
    return s;
}
string format(const char* fmt, ...) { va_list a; va_start(a, fmt); string s = vformat(fmt, a); va_end(a); return s; }

static std::deque<string> s_issues; static u64 s_issueCount = 0; // see logIssues
static void logText(LogLevel level, string text) {
    static const char* tag[] = {"info ", "warn ", "ERROR"};
    std::lock_guard lock(s_logMutex);
    f64 t = timeSeconds();
    fprintf(stderr, "[%8.3f] %s %s\n", t, tag[int(level)], text.c_str());
    fflush(stderr);
    if (s_logFile) { fprintf(s_logFile, "[%8.3f] %s %s\n", t, tag[int(level)], text.c_str()); fflush(s_logFile); }
    if (IsDebuggerPresent()) { OutputDebugStringA(text.c_str()); OutputDebugStringA("\n"); }
    s_logVersion++;
    if (level != LogLevel::Info && (s_issues.empty() || s_issues.back() != text)) { s_issues.push_back(text); s_issueCount++; if (s_issues.size() > 64) s_issues.pop_front(); }
    if (!s_log.empty() && s_log.back().text == text && s_log.back().level == level) { s_log.back().count++; return; } // collapse repeats
    if (s_log.size() > 4000) s_log.erase(s_log.begin(), s_log.begin() + 1000);
    s_log.push_back({level, t, 1, std::move(text)});
}
void logMessage(LogLevel level, const char* fmt, ...) { va_list a; va_start(a, fmt); string s = vformat(fmt, a); va_end(a); logText(level, std::move(s)); }
vector<string> logIssues(u64& seen) { std::lock_guard lock(s_logMutex); vector<string> r; const u64 first = s_issueCount - s_issues.size(); for (u64 i = max(seen, first); i < s_issueCount; i++) r.push_back(s_issues[size_t(i - first)]); seen = s_issueCount; return r; }
string closest(string_view name, const vector<string>& known) {
    size_t best = ~size_t(0), k = 0; for (size_t i = 0; i < known.size(); i++) { const string a = toLower(name), b = toLower(known[i]); vector<size_t> d(b.size() + 1); for (size_t x = 0; x < d.size(); x++) d[x] = x; for (size_t y = 1; y <= a.size(); y++) { size_t diag = d[0]; d[0] = y; for (size_t x = 1; x <= b.size(); x++) { const size_t up = d[x]; d[x] = min(min(d[x], d[x - 1]) + 1, diag + (a[y - 1] != b[x - 1])); diag = up; } } if (d.back() < best) best = d.back(), k = i; }
    if (known.empty()) return ""; string s = best <= max<size_t>(2, name.size() / 3) ? "; did you mean " + known[k] + "?" : "; known:"; if (best > max<size_t>(2, name.size() / 3)) for (size_t i = 0; i < known.size() && s.size() < 400; i++) s += (i ? ", " : " ") + known[i]; return s;
}
void logSnapshot(vector<LogEntry>& out, u64& version) {
    std::lock_guard lock(s_logMutex);
    if (version == s_logVersion) return;
    out = s_log; version = s_logVersion;
}
void logClear() { std::lock_guard lock(s_logMutex); s_log.clear(); s_logVersion++; }
void logToFile(const string& path) {
    std::lock_guard lock(s_logMutex);
    if (s_logFile) fclose(s_logFile);
    s_logFile = _wfsopen(widen(path).c_str(), L"w", 0x40 /*_SH_DENYNO*/);
}
void fatal(const char* fmt, ...) {
    va_list a; va_start(a, fmt); string s = vformat(fmt, a); va_end(a);
    logText(LogLevel::Error, "FATAL: " + s);
    if (!g_headless) MessageBoxW(nullptr, widen(s).c_str(), L"Core Engine", MB_OK | MB_ICONERROR);
    if (IsDebuggerPresent()) DebugBreak();
    TerminateProcess(GetCurrentProcess(), 3);
    abort();
}

std::wstring widen(string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
string narrow(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    string r(size_t(n), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), r.data(), n, nullptr, nullptr);
    return r;
}
string toLower(string_view s) { string r(s); for (char& c : r) if (c >= 'A' && c <= 'Z') c += 32; return r; }
bool endsWithNoCase(string_view s, string_view suf) { return s.size() >= suf.size() && toLower(s.substr(s.size() - suf.size())) == toLower(suf); }
bool containsNoCase(string_view s, string_view n) { return n.empty() || toLower(s).find(toLower(n)) != string::npos; }

// wyhash-style 64-bit hash: ~10 GB/s, good avalanche
static inline u64 wymix(u64 a, u64 b) { u64 hi, lo = _umul128(a, b, &hi); return lo ^ hi; }
static inline u64 rd8(const u8* p) { u64 v; memcpy(&v, p, 8); return v; }
u64 hashBytes(const void* data, size_t size, u64 seed) {
    const u8* p = static_cast<const u8*>(data);
    const u64 k0 = 0xa0761d6478bd642full, k1 = 0xe7037ed1a0b428dbull, k2 = 0x8ebc6af09c88c6e3ull;
    size_t n = size;
    while (n >= 32) { seed = wymix(rd8(p) ^ k0, rd8(p + 8) ^ seed) ^ wymix(rd8(p + 16) ^ k1, rd8(p + 24) ^ seed ^ k2); p += 32; n -= 32; }
    u8 tail[32] = {}; memcpy(tail, p, n);
    seed = wymix(rd8(tail) ^ k0, rd8(tail + 8) ^ seed) ^ wymix(rd8(tail + 16) ^ k1, rd8(tail + 24) ^ seed ^ k2);
    return wymix(seed ^ size, k1);
}
} // namespace core
