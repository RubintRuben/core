#include "base/file.h"
#include <filesystem>
#include <windows.h>
#include <shlobj.h>
#include <compressapi.h>
#include <shellapi.h>

namespace core::fs {
namespace sf = std::filesystem;
static sf::path P(string_view s) { // "/c/games" as Git Bash writes it means C:/games
    if (s.size() >= 2 && s[0] == '/' && isalpha(u8(s[1])) && (s.size() == 2 || s[2] == '/')) return sf::path(widen(string(1, char(toupper(s[1]))) + ":/" + string(s.substr(min(s.size(), size_t(3)))))); return sf::path(widen(s)); }
static string S(const sf::path& p) { return normalize(narrow(p.native())); }

string normalize(string_view path) {
    string s(path);
    for (char& c : s) if (c == '\\') c = '/';
    while (s.size() > 1 && s.back() == '/' && s[s.size() - 2] != ':') s.pop_back();
    return s;
}
string absolute(string_view p) { std::error_code e; return S(sf::absolute(P(p), e).lexically_normal()); }
string join(string_view a, string_view b) { return a.empty() ? normalize(b) : b.empty() ? normalize(a) : normalize(string(a) + "/" + string(b)); }
string parent(string_view p) { string s = normalize(p); size_t i = s.find_last_of('/'); return i == string::npos ? string() : s.substr(0, i); }
string fileName(string_view p) { string s = normalize(p); size_t i = s.find_last_of('/'); return i == string::npos ? s : s.substr(i + 1); }
string stem(string_view p) { string s = fileName(p); size_t i = s.find_last_of('.'); return i == string::npos || i == 0 ? s : s.substr(0, i); }
string extension(string_view p) { string s = fileName(p); size_t i = s.find_last_of('.'); return i == string::npos ? string() : toLower(s.substr(i)); }
string relative(string_view path, string_view base) {
    string p = normalize(path), b = normalize(base) + "/";
    return p.size() > b.size() && toLower(string_view(p).substr(0, b.size())) == toLower(b) ? p.substr(b.size()) : p;
}
bool exists(string_view p) { std::error_code e; return sf::exists(P(p), e); }
bool isDirectory(string_view p) { std::error_code e; return sf::is_directory(P(p), e); }
bool createDirectories(string_view p) { std::error_code e; sf::create_directories(P(p), e); return isDirectory(p); }
bool copyFile(string_view a, string_view b) { std::error_code e; createDirectories(parent(b)); return sf::copy_file(P(a), P(b), sf::copy_options::overwrite_existing, e); }
bool moveFile(string_view a, string_view b) { return MoveFileExW(P(a).c_str(), P(b).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0; }
bool recycle(string_view p) {
    std::wstring w = P(p).make_preferred().native(); w.push_back(0);
    SHFILEOPSTRUCTW op{}; op.wFunc = FO_DELETE; op.pFrom = w.c_str(); op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING /* Windows asks when it does not fit into the bin */ | FOF_NOERRORUI | (isDirectory(p) ? 0 : FOF_SILENT);
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}
static HANDLE openRead(string_view p) { return CreateFileW(P(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr); }
template <class C> static bool readAll(string_view p, C& out) {
    HANDLE h = openRead(p);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz); out.resize(size_t(sz.QuadPart));
    size_t at = 0;
    while (at < out.size()) { DWORD n = 0; if (!ReadFile(h, out.data() + at, DWORD(std::min<size_t>(out.size() - at, 1u << 30)), &n, nullptr) || !n) break; at += n; }
    CloseHandle(h);
    return at == out.size();
}
// Finished games keep their data in a form that Windows can unpack by itself (LZMS): 12 bytes of header, then the data
static constexpr u32 kPacked = 0x4B415043; // CPAK
vector<u8> pack(span<const u8> d) {
    vector<u8> o(12 + d.size() + 65536); COMPRESSOR_HANDLE h = nullptr; SIZE_T n = 0; const bool ok = CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h) && Compress(h, d.data(), d.size(), o.data() + 12, o.size() - 12, &n); if (h) CloseCompressor(h); if (!ok || n + 12 >= d.size()) return {d.begin(), d.end()};
    const u64 size = d.size(); memcpy(o.data(), &kPacked, 4); memcpy(o.data() + 4, &size, 8); o.resize(12 + n); return o;
}
static bool packedSize(const void* p, size_t n, u64& size) { u32 m; if (n < 12) return false; memcpy(&m, p, 4); memcpy(&size, static_cast<const u8*>(p) + 4, 8); return m == kPacked; }
template <class C> static bool unpackAll(C& b) {
    u64 size; if (!packedSize(b.data(), b.size(), size)) return true; if (size > 1ull << 34) return false; C o; o.resize(size_t(size)); DECOMPRESSOR_HANDLE h = nullptr; SIZE_T n = 0; const bool ok = CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h) && Decompress(h, b.data() + 12, b.size() - 12, o.data(), o.size(), &n) && n == size; if (h) CloseDecompressor(h); if (ok) b = std::move(o); return ok;
}
bool unpack(vector<u8>& b) { return unpackAll(b); }
bool readFile(string_view p, vector<u8>& out) { return readAll(p, out) && unpackAll(out); }
bool readText(string_view p, string& out) { return readAll(p, out) && unpackAll(out); }
bool writeFile(string_view path, const void* data, size_t size) {
    createDirectories(parent(path));
    static std::atomic<u32> counter{0};
    string tmp = string(path) + format(".%u.%u.tmp", GetCurrentProcessId(), counter++);
    HANDLE h = CreateFileW(P(tmp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t at = 0; bool ok = true;
    while (at < size) { DWORD n = 0; if (!WriteFile(h, static_cast<const u8*>(data) + at, DWORD(std::min<size_t>(size - at, 1u << 30)), &n, nullptr)) { ok = false; break; } at += n; }
    CloseHandle(h);
    if (ok) ok = MoveFileExW(P(tmp).c_str(), P(path).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(P(tmp).c_str());
    return ok;
}
vector<Entry> list(string_view dir, bool recursive) {
    vector<Entry> out; std::error_code e;
    auto add = [&](const sf::directory_entry& d) {
        std::error_code x; Entry en; en.path = S(d.path()); en.name = fileName(en.path); en.directory = d.is_directory(x);
        en.size = en.directory ? 0 : u64(d.file_size(x)); en.mtime = u64(d.last_write_time(x).time_since_epoch().count()); out.push_back(std::move(en));
    };
    if (recursive) { for (auto it = sf::recursive_directory_iterator(P(dir), sf::directory_options::skip_permission_denied, e); !e && it != sf::recursive_directory_iterator(); it.increment(e)) {
        if (it->path().filename().native().starts_with(L".")) { if (it->is_directory(e)) it.disable_recursion_pending(); continue; }
        add(*it); } }
    else for (auto& d : sf::directory_iterator(P(dir), sf::directory_options::skip_permission_denied, e)) if (!d.path().filename().native().starts_with(L".")) add(d);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.directory != b.directory ? a.directory : toLower(a.name) < toLower(b.name); });
    return out;
}
static u64 timeNow() { FILETIME t; GetSystemTimeAsFileTime(&t); return u64(t.dwHighDateTime) << 32 | t.dwLowDateTime; }
f64 age(string_view p) { const u64 t = modifiedTime(p), now = timeNow(); return t && now > t ? f64(now - t) / 864e9 : 0; }
bool touch(string_view p) { HANDLE h = CreateFileW(P(p).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return false; FILETIME t; GetSystemTimeAsFileTime(&t); const bool ok = SetFileTime(h, nullptr, nullptr, &t); CloseHandle(h); return ok; }
bool removeFile(string_view p) { return DeleteFileW(P(p).c_str()); }
struct Watcher::Impl { std::atomic<bool> changed{false}, broken{false}, stop{false}; vector<std::pair<HANDLE, std::thread>> dirs; };
void Watcher::watch(const vector<string>& dirs) {
    if (m && dirs == m_dirs) return; m_dirs = dirs; if (m) { m->stop = true; for (auto& [h, t] : m->dirs) { while (WaitForSingleObject(HANDLE(t.native_handle()), 1) == WAIT_TIMEOUT) CancelSynchronousIo(HANDLE(t.native_handle())); t.join(); CloseHandle(h); } delete m; m = nullptr; } if (dirs.empty()) return; m = new Impl;
    for (auto& d : dirs) { HANDLE h = CreateFileW(P(d).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr); if (h == INVALID_HANDLE_VALUE) { m->broken = true; continue; }
        m->dirs.push_back({h, std::thread([h, q = m] { alignas(8) static thread_local u8 b[32768]; DWORD n = 0;
            while (!q->stop) { if (!ReadDirectoryChangesW(h, b, sizeof b, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE, &n, nullptr, nullptr)) { if (!q->stop) q->broken = true; return; } if (!n) { q->changed = true; continue; } /* too many at once to name them */
                for (const u8* p = b;;) { auto* i = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(p); const std::wstring_view f(i->FileName, i->FileNameLength / 2); if (f.rfind(L".core", 0) != 0 && f.rfind(L".git", 0) != 0) q->changed = true; if (!i->NextEntryOffset) break; p += i->NextEntryOffset; } } })}); }
}
bool Watcher::changed() { return !m || m->changed.exchange(false) || m->broken; }
u64 modifiedTime(string_view p) { WIN32_FILE_ATTRIBUTE_DATA d; return GetFileAttributesExW(P(p).c_str(), GetFileExInfoStandard, &d) ? (u64(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime) : 0; }
u64 fileSize(string_view p) { WIN32_FILE_ATTRIBUTE_DATA d; return GetFileAttributesExW(P(p).c_str(), GetFileExInfoStandard, &d) ? (u64(d.nFileSizeHigh) << 32 | d.nFileSizeLow) : 0; }
string executableDir() { wchar_t b[2048]; DWORD n = GetModuleFileNameW(nullptr, b, 2048); return parent(narrow({b, n})); }
static string knownFolder(REFKNOWNFOLDERID id) { PWSTR w = nullptr; string s; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &w))) s = normalize(narrow(w)); CoTaskMemFree(w); return s; }
string localAppData() { return join(knownFolder(FOLDERID_LocalAppData), "CoreEngine"); }
string documentsDir() { return knownFolder(FOLDERID_Documents); }
string homeDir() { return knownFolder(FOLDERID_Profile); }

bool MappedFile::open(string_view path) {
    close();
    HANDLE f = openRead(path);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(f, &sz);
    HANDLE m = sz.QuadPart ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    const void* v = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (!v) { if (m) CloseHandle(m); CloseHandle(f); return false; }
    m_file = f; m_map = m; m_data = static_cast<const u8*>(v); m_size = size_t(sz.QuadPart);
    return true;
}
void MappedFile::close() {
    if (m_data) UnmapViewOfFile(m_data);
    if (m_map) CloseHandle(m_map);
    if (m_file) CloseHandle(m_file);
    m_data = nullptr; m_size = 0; m_file = m_map = nullptr;
}
// Console programs write in the OEM code page or in UTF-8, sometimes both in one run: every line that is not valid UTF-8 is converted.
static string consoleToUtf8(const string& in) {
    string out; out.reserve(in.size()); for (size_t i = 0; i < in.size();) {
        size_t e = in.find('\n', i); e = e == string::npos ? in.size() : e + 1; string_view l = string_view(in).substr(i, e - i); i = e;
        if (std::all_of(l.begin(), l.end(), [](char c) { return u8(c) < 128; }) || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, l.data(), int(l.size()), nullptr, 0) > 0) { out += l; continue; }
        std::wstring w(l.size() + 1, 0); w.resize(size_t(MultiByteToWideChar(CP_OEMCP, 0, l.data(), int(l.size()), w.data(), int(w.size())))); out += narrow(w);
    } return out;
}
i32 runProcess(const string& cmd, string* output, const string& cwd, u32 timeoutMs) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi{}; std::wstring w = widen(cmd), wd = widen(cwd);
    BOOL ok = CreateProcessW(nullptr, w.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, cwd.empty() ? nullptr : wd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return -1; }
    const f64 start = timeSeconds(); char buf[4096]; DWORD n = 0; bool timedOut = false;
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail) { if (!ReadFile(rd, buf, sizeof buf, &n, nullptr) || !n) break; if (output) output->append(buf, n); continue; }
        if (WaitForSingleObject(pi.hProcess, 10) == WAIT_OBJECT_0) { PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr); if (!avail) break; }
        if (timeoutMs && (timeSeconds() - start) * 1000 > timeoutMs) { TerminateProcess(pi.hProcess, 258); timedOut = true; break; }
    }
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD code = DWORD(-1); GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(rd);
    if (output) *output = consoleToUtf8(*output);
    return timedOut ? -2 : i32(code);
}
} // namespace core::fs
