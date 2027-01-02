// Core Engine - fundamental types, logging, asserts, small utilities. Included everywhere, keep it light.
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <memory>
#include <functional>
#include <atomic>
#include <utility>
#include <algorithm>
#include <unordered_map>

#if defined(CORE_ENGINE_BUILD)
#define CORE_API __declspec(dllexport)
#else
#define CORE_API __declspec(dllimport)
#endif

namespace core {
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using i8 = int8_t; using i16 = int16_t; using i32 = int32_t; using i64 = int64_t;
using f32 = float; using f64 = double;
using std::string; using std::string_view; using std::vector; using std::span;
template <class K, class V> using hash_map = std::unordered_map<K, V>;

inline constexpr u32 kEngineVersion = 1;
inline constexpr const char* kEngineVersionString = "0.7.1";

// ---- logging ----------------------------------------------------------------------------------------------------
enum class LogLevel : u8 { Info, Warn, Error };
CORE_API void logMessage(LogLevel level, const char* fmt, ...);
struct LogEntry { LogLevel level; f64 time; u32 count; string text; };
CORE_API vector<string> logIssues(u64& seen); // warnings and errors since the last call with the same counter
CORE_API string closest(string_view name, const vector<string>& known); // " - did you mean X? Known: a, b, c", for messages about typing errors
CORE_API void logSnapshot(vector<LogEntry>& out, u64& version); // copies only when version changed
CORE_API void logClear();
CORE_API void logToFile(const string& path);
CORE_API void installCrashHandler(); // logs a call stack when the program crashes
#define CORE_INFO(...) ::core::logMessage(::core::LogLevel::Info, __VA_ARGS__)
#define CORE_WARN(...) ::core::logMessage(::core::LogLevel::Warn, __VA_ARGS__)
#define CORE_ERROR(...) ::core::logMessage(::core::LogLevel::Error, __VA_ARGS__)

[[noreturn]] CORE_API void fatal(const char* fmt, ...); // logs, shows a message box (unless headless), exits
CORE_API extern bool g_headless;                       // no message boxes, no visible window
#define CORE_CHECK(cond, ...) do { if (!(cond)) [[unlikely]] ::core::fatal(__VA_ARGS__); } while (0)

// ---- time -------------------------------------------------------------------------------------------------------
CORE_API f64 timeSeconds(); // monotonic, since process start

// ---- strings ----------------------------------------------------------------------------------------------------
CORE_API string format(const char* fmt, ...);
CORE_API std::wstring widen(string_view s);
CORE_API string narrow(std::wstring_view s);
CORE_API string toLower(string_view s);
CORE_API bool endsWithNoCase(string_view s, string_view suffix);
CORE_API bool containsNoCase(string_view s, string_view needle);

// ---- hashing ----------------------------------------------------------------------------------------------------
CORE_API u64 hashBytes(const void* data, size_t size, u64 seed = 0x9E3779B97F4A7C15ull);
inline u64 hashString(string_view s, u64 seed = 0x9E3779B97F4A7C15ull) { return hashBytes(s.data(), s.size(), seed); }
inline u64 hashCombine(u64 a, u64 b) { return (a ^ (b + 0x9E3779B97F4A7C15ull + (a << 12) + (a >> 4))) * 0xff51afd7ed558ccdull; }

// ---- misc -------------------------------------------------------------------------------------------------------
template <class T> constexpr T alignUp(T v, T a) { return (v + a - 1) & ~(a - 1); }
template <class F> struct Defer { F f; ~Defer() { f(); } }; // relies on guaranteed copy elision
struct DeferMaker { template <class F> Defer<F> operator+(F f) const { return Defer<F>{std::move(f)}; } };
#define CORE_CAT2(a, b) a##b
#define CORE_CAT(a, b) CORE_CAT2(a, b)
#define CORE_DEFER const auto CORE_CAT(_defer_, __LINE__) = ::core::DeferMaker{} + [&]()

struct NoCopy { NoCopy() = default; NoCopy(const NoCopy&) = delete; NoCopy& operator=(const NoCopy&) = delete; };
} // namespace core
