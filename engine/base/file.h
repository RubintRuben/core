// Core Engine - file system helpers. All paths are UTF-8 with forward slashes.
#pragma once
#include "base/base.h"

namespace core::fs {
CORE_API string normalize(string_view path); // forward slashes, no trailing slash
CORE_API string absolute(string_view path);
CORE_API string join(string_view a, string_view b);
CORE_API string parent(string_view path);
CORE_API string fileName(string_view path);
CORE_API string stem(string_view path);
CORE_API string extension(string_view path); // lower case, with dot
CORE_API string relative(string_view path, string_view base); // returns path unchanged when it is not below base

CORE_API bool exists(string_view path);
CORE_API bool isDirectory(string_view path);
CORE_API bool createDirectories(string_view path);
CORE_API bool copyFile(string_view from, string_view to);
CORE_API bool moveFile(string_view from, string_view to);
CORE_API bool recycle(string_view path); // moves to the Windows recycle bin
CORE_API bool readFile(string_view path, vector<u8>& out);
CORE_API bool readText(string_view path, string& out);
CORE_API bool writeFile(string_view path, const void* data, size_t size); // atomic: writes a temp file, then renames
CORE_API vector<u8> pack(span<const u8> data); // small, for files of finished games; readFile and readText unpack such files by themselves
CORE_API bool unpack(vector<u8>& data); // false = damaged; anything that was not packed stays as it is
inline bool writeText(string_view path, string_view text) { return writeFile(path, text.data(), text.size()); }

struct Entry { string name; string path; bool directory; u64 size; u64 mtime; };
CORE_API vector<Entry> list(string_view dir, bool recursive = false);
CORE_API u64 modifiedTime(string_view path); // 0 when missing
CORE_API u64 fileSize(string_view path);
CORE_API f64 age(string_view path); // days since it was last written, 0 when missing
CORE_API bool touch(string_view path); // written now
CORE_API bool removeFile(string_view path);

CORE_API string executableDir();
CORE_API string localAppData(); // %LOCALAPPDATA%/CoreEngine
CORE_API string documentsDir();
CORE_API string homeDir(); // C:/Users/<name>

// Read-only memory mapped file. Copy-free source for GPU uploads.
class CORE_API MappedFile : NoCopy {
public:
    MappedFile() = default;
    ~MappedFile() { close(); }
    bool open(string_view path);
    void close();
    const u8* data() const { return m_data; }
    size_t size() const { return m_size; }
private:
    const u8* m_data = nullptr; size_t m_size = 0; void *m_file = nullptr, *m_map = nullptr;
};
// Windows tells when a file in these folders was written, made, renamed or deleted. Asking for the time of every file instead takes 20 ms in a big project: a jerk of the picture, twice a second
class CORE_API Watcher : NoCopy {
public:
    ~Watcher() { watch({}); }
    void watch(const vector<string>& dirs); // these from now on, with everything in them except .core and .git
    bool changed();                         // since the last question; also true when a folder cannot be watched
private:
    struct Impl; Impl* m = nullptr; vector<string> m_dirs;
};
CORE_API i32 runProcess(const string& commandLine, string* output = nullptr, const string& cwd = {}, u32 timeoutMs = 0); // returns the exit code, -1 on failure
} // namespace core::fs
