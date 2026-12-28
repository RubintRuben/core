// CoreSetup.exe: installs Core Engine for the current user, no administrator needed. The same program without its load is uninstall.exe.
// What it installs hangs at the end of the file: [program][zip][u64 start of the zip]["COREZIP1"], put there by tools/release.py.
//   CoreSetup.exe [/S silent] [/D=folder] [/nodesktop] [/nostart]        uninstall.exe [/S]
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <objidl.h>
#include <algorithm>
using std::max; using std::min;
#include <gdiplus.h>
#include <miniz.h>
#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
namespace fs = std::filesystem;
using std::wstring; using std::string;
#define WIDE2(x) L##x
#define WIDE(x) WIDE2(x)

static bool hu = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_HUNGARIAN;
static const wchar_t* T(const wchar_t* en, const wchar_t* h) { return hu ? h : en; }
static wstring wide(const string& s) { if (s.empty()) return {}; int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0); wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n); return w; }
static wstring known(REFKNOWNFOLDERID id) { PWSTR p = nullptr; wstring r; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p; CoTaskMemFree(p); return r; }
static wstring self() { wchar_t b[2048]; GetModuleFileNameW(nullptr, b, 2048); return b; }
static const wchar_t* kKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CoreEngine";

static struct { HANDLE file = INVALID_HANDLE_VALUE, map = nullptr; const unsigned char* p = nullptr; unsigned long long size = 0, zip = 0; } load; // the program itself, mapped
static bool openLoad() {
    load.file = CreateFileW(self().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); LARGE_INTEGER z; if (load.file == INVALID_HANDLE_VALUE || !GetFileSizeEx(load.file, &z)) return false; load.size = z.QuadPart; load.map = CreateFileMappingW(load.file, nullptr, PAGE_READONLY, 0, 0, nullptr); if (!load.map) return false;
    load.p = static_cast<const unsigned char*>(MapViewOfFile(load.map, FILE_MAP_READ, 0, 0, 0)); if (!load.p || load.size < 16 || memcmp(load.p + load.size - 8, "COREZIP1", 8)) return false; memcpy(&load.zip, load.p + load.size - 16, 8); return load.zip < load.size - 16;
}

static struct { wstring dir, error; bool desktop = true, launch = true, silent = false, uninstall = false; std::atomic<int> progress{0}; std::atomic<int> state{0}; } job; // state: 0 asking, 1 working, 2 done, 3 failed

static bool shortcut(const wstring& at, const wstring& target, const wstring& dir) {
    IShellLinkW* l = nullptr; IPersistFile* f = nullptr; if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&l)))) return false; l->SetPath(target.c_str()); l->SetWorkingDirectory(dir.c_str()); l->SetIconLocation(target.c_str(), 0); l->SetDescription(L"Core Engine"); bool ok = SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&f))) && SUCCEEDED(f->Save(at.c_str(), TRUE)); if (f) f->Release(); l->Release(); return ok;
}
static bool write(const fs::path& to, const void* p, size_t n) { // a file that is in use is moved out of the way
    std::error_code e; fs::create_directories(to.parent_path(), e); for (int i = 0; i < 2; i++) { HANDLE h = CreateFileW(to.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); if (h != INVALID_HANDLE_VALUE) { DWORD w = 0; bool ok = WriteFile(h, p, DWORD(n), &w, nullptr) && w == n; CloseHandle(h); return ok; } fs::path aside = to; aside += L"." + std::to_wstring(GetTickCount()) + L".old"; if (!MoveFileExW(to.c_str(), aside.c_str(), 0)) return false; } return false;
}
static void setText(HKEY k, const wchar_t* n, const wstring& v) { RegSetValueExW(k, n, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), DWORD((v.size() + 1) * 2)); }
static void setNumber(HKEY k, const wchar_t* n, DWORD v) { RegSetValueExW(k, n, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), 4); }
static bool install() {
    std::error_code e; const fs::path dir = job.dir; fs::create_directories(dir, e); if (!fs::is_directory(dir, e)) { job.error = T(L"This folder cannot be created.", L"Ez a mappa nem hozható létre."); return false; }
    mz_zip_archive z{}; if (!mz_zip_reader_init_mem(&z, load.p + load.zip, size_t(load.size - 16 - load.zip), 0)) { job.error = T(L"The setup file is damaged. Download it again.", L"A telepítő sérült, töltsd le újra."); return false; } unsigned long long all = 1, done = 0; const mz_uint n = mz_zip_reader_get_num_files(&z); mz_zip_archive_file_stat s; for (mz_uint i = 0; i < n; i++) if (mz_zip_reader_file_stat(&z, i, &s)) all += s.m_uncomp_size;
    for (mz_uint i = 0; i < n; i++) { if (!mz_zip_reader_file_stat(&z, i, &s) || mz_zip_reader_is_file_a_directory(&z, i)) continue; const string name = s.m_filename; if (name.find("..") != string::npos || name.find(':') != string::npos) continue; size_t q = 0; void* p = mz_zip_reader_extract_to_heap(&z, i, &q, 0); const bool ok = p && write(dir / wide(name), p, q); mz_free(p); if (!ok) { mz_zip_reader_end(&z); job.error = wstring(T(L"Cannot write ", L"Nem írható: ")) + wide(name); return false; } done += s.m_uncomp_size; job.progress = int(done * 1000 / all); }
    mz_zip_reader_end(&z); const wstring exe = (dir / L"bin" / L"CoreEditor.exe").make_preferred().wstring(), un = (dir / L"uninstall.exe").make_preferred().wstring(), bin = (dir / L"bin").make_preferred().wstring(); write(un, load.p, size_t(load.zip));
    shortcut(known(FOLDERID_Programs) + L"\\Core Engine.lnk", exe, bin); if (job.desktop) shortcut(known(FOLDERID_Desktop) + L"\\Core Engine.lnk", exe, bin);
    HKEY k; if (!RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr)) { setText(k, L"DisplayName", L"Core Engine"); setText(k, L"DisplayVersion", WIDE(CORE_VERSION)); setText(k, L"DisplayIcon", exe); setText(k, L"Publisher", L"Core Engine"); setText(k, L"InstallLocation", dir.wstring()); setText(k, L"UninstallString", L"\"" + un + L"\""); setText(k, L"QuietUninstallString", L"\"" + un + L"\" /S"); setNumber(k, L"NoModify", 1); setNumber(k, L"NoRepair", 1); setNumber(k, L"EstimatedSize", DWORD(all / 1024)); RegCloseKey(k); }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); job.progress = 1000; return true;
}
// Removes the files the setup or an update brought, and what the engine itself keeps there. Anything else in the folder stays, projects are somewhere else anyway
static bool uninstall() {
    std::error_code e; const fs::path dir = job.dir; HANDLE h = CreateFileW((dir / L"installed.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) { job.error = T(L"Core Engine is not installed here.", L"Itt nincs telepítve a Core Engine."); return false; } LARGE_INTEGER z; GetFileSizeEx(h, &z); string t(size_t(z.QuadPart), 0); DWORD r = 0; ReadFile(h, t.data(), DWORD(t.size()), &r, nullptr); CloseHandle(h);
    std::vector<fs::path> files; for (size_t a = 0; (a = t.find('"', a)) != string::npos;) { size_t b = t.find('"', a + 1); if (b == string::npos) break; size_t c = b + 1; while (c < t.size() && isspace((unsigned char)t[c])) c++; if (c < t.size() && t[c] == ':') { c++; while (c < t.size() && isspace((unsigned char)t[c])) c++; if (c < t.size() && t[c] == '{') { const string n = t.substr(a + 1, b - a - 1); if (n != "files" && n.find("..") == string::npos && n.find(':') == string::npos) files.push_back(dir / wide(n)); } } a = b + 1; }
    for (const wchar_t* x : {L"installed.json", L"uninstall.exe", L"editor.json", L"editor.ini", L"build/editor.log", L"build/vcenv.txt"}) files.push_back(dir / x); for (const wchar_t* x : {L"build/shadercache", L"update"}) fs::remove_all(dir / x, e);
    int n = 0; bool busy = false; for (auto& f : files) { if (fs::exists(f, e) && !fs::remove(f, e)) busy = true; job.progress = int(++n * 900 / files.size()); } std::vector<fs::path> dirs; for (fs::recursive_directory_iterator i(dir, e), end; i != end; i.increment(e)) { if (i->is_directory(e)) dirs.push_back(i->path()); else if (i->path().extension() == L".old") fs::remove(i->path(), e); } std::sort(dirs.rbegin(), dirs.rend()); for (auto& d : dirs) RemoveDirectoryW(d.c_str()); RemoveDirectoryW(dir.c_str());
    if (busy) { job.error = T(L"Some files are in use. Close Core Engine and try again.", L"Néhány fájl használatban van. Zárd be a Core Engine-t, és próbáld újra."); return false; } DeleteFileW((known(FOLDERID_Programs) + L"\\Core Engine.lnk").c_str()); DeleteFileW((known(FOLDERID_Desktop) + L"\\Core Engine.lnk").c_str()); RegDeleteKeyW(HKEY_CURRENT_USER, kKey); job.progress = 1000; return true;
}
static void run() { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); const bool ok = job.uninstall ? uninstall() : install(); job.state = ok ? 2 : 3; CoUninitialize(); }
static void start() { const wstring exe = job.dir + L"\\bin\\CoreEditor.exe"; ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, (job.dir + L"\\bin").c_str(), SW_SHOWNORMAL); }

// ---- window ----------------------------------------------------------------------------------------------------------------------
using namespace Gdiplus;
static HWND wnd; static float dpi = 1; static int hot = 0, held = 0; static Image* picture; static float shown = 0;
enum { Browse = 1, Desktop, Launch, Go, Path }; struct Box { int id; float x, y, w, h; }; static const Box boxes[] = {{Browse, 560, 176, 116, 40}, {Desktop, 250, 240, 420, 30}, {Launch, 250, 276, 420, 30}, {Go, 466, 336, 210, 52}, {Path, 250, 176, 300, 40}};
static const Box& box(int id) { for (auto& b : boxes) if (b.id == id) return b; return boxes[0]; }
static bool active(int id) { const int s = job.state; if (id == Path) return false; if (id == Go) return s != 1; if (job.uninstall) return false; return id == Launch ? s == 0 || s == 2 || s == 3 : s == 0 || s == 3; }
static int under(int x, int y) { for (auto& b : boxes) if (active(b.id) && x / dpi >= b.x && x / dpi < b.x + b.w && y / dpi >= b.y && y / dpi < b.y + b.h) return b.id; return 0; }
static void plate(Graphics& g, const Box& b, Color c, float r, Color edge = Color(0, 0, 0, 0)) { GraphicsPath p; const float d = r * 2; p.AddArc(b.x, b.y, d, d, 180, 90); p.AddArc(b.x + b.w - d, b.y, d, d, 270, 90); p.AddArc(b.x + b.w - d, b.y + b.h - d, d, d, 0, 90); p.AddArc(b.x, b.y + b.h - d, d, d, 90, 90); p.CloseFigure(); SolidBrush q(c); g.FillPath(&q, &p); if (edge.GetA()) { Pen e(edge, 1); g.DrawPath(&e, &p); } }
static void text(Graphics& g, const wstring& s, float x, float y, float w, float h, float size, Color c, bool bold = false, StringAlignment a = StringAlignmentNear) { FontFamily f(bold ? L"Segoe UI Semibold" : L"Segoe UI"); Font n(&f, size, FontStyleRegular, UnitPixel); StringFormat o; o.SetAlignment(a); o.SetLineAlignment(StringAlignmentCenter); o.SetTrimming(StringTrimmingEllipsisPath); if (h < 50) o.SetFormatFlags(StringFormatFlagsNoWrap); SolidBrush b(c); g.DrawString(s.c_str(), -1, &n, RectF(x, y, w, h), &o, &b); }
static void paint(HDC dc, int W, int H) {
    Bitmap back(W, H, PixelFormat32bppPARGB); { Graphics g(&back); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit); g.Clear(Color(23, 24, 28)); g.ScaleTransform(dpi, dpi); const Color white(236, 238, 242), dim(150, 154, 164), orange(240, 110, 28); const int s = job.state;
        { LinearGradientBrush b(RectF(0, 0, 222, 420), Color(38, 32, 30), Color(24, 25, 29), LinearGradientModeVertical); g.FillRectangle(&b, 0, 0, 222, 420); GraphicsPath p; p.AddEllipse(-20, 50, 262, 262); PathGradientBrush q(&p); q.SetCenterColor(Color(70, 255, 120, 30)); Color none(0, 255, 120, 30); int n = 1; q.SetSurroundColors(&none, &n); g.FillPath(&q, &p); if (picture) g.DrawImage(picture, 26.f, 96.f, 170.f, 170.f); }
        text(g, L"Core Engine", 250, 34, 430, 50, 36, white, true); text(g, job.uninstall ? T(L"Uninstall", L"Eltávolítás") : wstring(T(L"Version ", L"Verzió: ")) + WIDE(CORE_VERSION), 252, 82, 430, 26, 15, dim);
        if (job.uninstall) text(g, s == 2 ? T(L"Core Engine was removed. Your projects are untouched.", L"A Core Engine lekerült a gépről. A projektjeid megmaradtak.") : T(L"This removes the engine. Your projects stay where they are.", L"Ez a motort távolítja el. A projektjeid a helyükön maradnak."), 250, 150, 426, 60, 16, white);
        else { text(g, T(L"Folder", L"Hova kerüljön?"), 250, 144, 420, 26, 15, dim); plate(g, box(Path), Color(33, 35, 40), 7, Color(58, 61, 69)); text(g, job.dir, 262, 176, 278, 40, 14, white); plate(g, box(Browse), hot == Browse ? Color(62, 65, 74) : Color(48, 51, 58), 7); text(g, T(L"Browse", L"Tallózás"), 560, 176, 116, 40, 15, active(Browse) ? white : dim, false, StringAlignmentCenter);
            auto check = [&](int id, bool on, const wchar_t* t) { const Box& b = box(id); const Box c{0, b.x, b.y + 4, 22, 22}; plate(g, c, on ? orange : Color(33, 35, 40), 5, on ? orange : hot == id ? Color(140, 145, 155) : Color(80, 84, 94)); if (on) { Pen p(Color(255, 255, 255), 2.4f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); PointF v[] = {{c.x + 5.5f, c.y + 11.5f}, {c.x + 9.5f, c.y + 15.5f}, {c.x + 16.5f, c.y + 7}}; g.DrawLines(&p, v, 3); } text(g, t, b.x + 32, b.y, b.w - 32, b.h, 15, active(id) ? white : dim); };
            check(Desktop, job.desktop, T(L"Shortcut on the desktop", L"Parancsikon az asztalra")); check(Launch, job.launch, T(L"Start it when it is ready", L"Indítás, ha elkészült")); }
        if (s == 1 || (s == 2 && !job.uninstall)) { const Box r{0, 250, 358, s == 2 ? 200.f : 200.f, 8}; plate(g, r, Color(48, 51, 58), 4); if (shown > .04f) plate(g, {0, r.x, r.y, r.w * min(shown, 1.f), r.h}, orange, 4); text(g, s == 2 ? T(L"Ready", L"Kész") : T(L"Working ...", L"Dolgozom ..."), 250, 328, 200, 26, 14, dim); }
        if (s == 3) text(g, job.error, 250, 322, 206, 76, 13, Color(255, 128, 110)); const Color c = !active(Go) ? Color(70, 60, 54) : held == Go && hot == Go ? Color(205, 88, 16) : hot == Go ? Color(255, 132, 48) : orange; plate(g, box(Go), c, 9);
        text(g, job.uninstall ? s == 2 ? T(L"Close", L"Bezárás") : T(L"Uninstall", L"Eltávolítás") : s == 2 ? job.launch ? T(L"Start", L"Indítás") : T(L"Close", L"Bezárás") : s == 3 ? T(L"Try again", L"Újra") : T(L"Install", L"Telepítés"), 466, 336, 210, 52, 18, active(Go) ? Color(255, 255, 255) : dim, true, StringAlignmentCenter); }
    Graphics(dc).DrawImage(&back, 0, 0, W, H);
}
static void pickFolder() { IFileOpenDialog* d = nullptr; if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return; d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM); IShellItem* i = nullptr; PWSTR p = nullptr; if (SUCCEEDED(d->Show(wnd)) && SUCCEEDED(d->GetResult(&i)) && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) { fs::path q = p; job.dir = (q.filename() == L"Core Engine" ? q : q / L"Core Engine").wstring(); CoTaskMemFree(p); } if (i) i->Release(); d->Release(); InvalidateRect(wnd, nullptr, FALSE); } // never straight into a folder with other things in it
static void click(int id) { if (id == Browse) pickFolder(); if (id == Desktop) job.desktop = !job.desktop; if (id == Launch) job.launch = !job.launch; if (id == Go) { if (job.state == 2) { DestroyWindow(wnd); return; } job.state = 1; job.progress = 0; shown = 0; std::thread(run).detach(); } InvalidateRect(wnd, nullptr, FALSE); }
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT p; HDC dc = BeginPaint(h, &p); RECT r; GetClientRect(h, &r); paint(dc, r.right, r.bottom); EndPaint(h, &p); return 0; } case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: { const int u = under(GET_X_LPARAM(l), GET_Y_LPARAM(l)); if (u != hot) { hot = u; InvalidateRect(h, nullptr, FALSE); } TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); return 0; } case WM_MOUSELEAVE: hot = 0; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: held = under(GET_X_LPARAM(l), GET_Y_LPARAM(l)); SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0; case WM_LBUTTONUP: { ReleaseCapture(); const int u = under(GET_X_LPARAM(l), GET_Y_LPARAM(l)), was = held; held = 0; if (u && u == was) click(u); else InvalidateRect(h, nullptr, FALSE); return 0; }
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, hot ? IDC_HAND : IDC_ARROW)); return TRUE; } break; case WM_KEYDOWN: if (w == VK_RETURN && active(Go)) click(Go); if (w == VK_ESCAPE && job.state != 1) DestroyWindow(h); return 0;
    case WM_TIMER: { const float to = float(job.progress) / 1000; static int last = -1; if (job.state == 1 || std::abs(shown - to) > .001f || last != job.state) { shown += (to - shown) * .35f; if (std::abs(shown - to) < .002f) shown = to; last = job.state; InvalidateRect(h, nullptr, FALSE); } return 0; }
    case WM_CLOSE: if (job.state == 1) return 0; break; case WM_DESTROY: PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

// The place of an earlier installation is only offered when it is one, and never below the folder for temporary files, which Windows clears
static bool stillThere(const wstring& dir) {
    std::error_code e; if (!fs::exists(fs::path(dir) / L"installed.json", e)) return false; wchar_t a[MAX_PATH], b[MAX_PATH]; if (!GetTempPathW(MAX_PATH, a) || !GetLongPathNameW(a, b, MAX_PATH)) return true; const size_t n = wcslen(b); return _wcsnicmp(dir.c_str(), b, n) != 0;
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); int n = 0; PWSTR* v = CommandLineToArgvW(GetCommandLineW(), &n); wstring from; for (int i = 1; i < n; i++) { const wstring a = v[i]; if (a == L"/S") job.silent = true; else if (a.rfind(L"/D=", 0) == 0) job.dir = fs::path(a.substr(3)).make_preferred().wstring(); else if (a == L"/nodesktop") job.desktop = false; else if (a == L"/nostart") job.launch = false; else if (a.rfind(L"/from=", 0) == 0) from = a.substr(6); }
    if (!openLoad()) { job.uninstall = true; if (from.empty()) { // a program cannot delete itself: go on from a copy
            wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t); const wstring copy = wstring(t) + L"core_uninstall.exe"; if (load.p) UnmapViewOfFile(load.p); CloseHandle(load.map); CloseHandle(load.file); const wstring here = fs::path(self()).parent_path().wstring(); if (!fs::exists(fs::path(here) / L"installed.json")) { MessageBoxW(nullptr, T(L"This setup file is incomplete. Download it again.", L"Ez a telepítő hiányos, töltsd le újra."), L"Core Engine", MB_ICONERROR); return 1; }
            CopyFileW(self().c_str(), copy.c_str(), FALSE); wstring line = L"\"" + copy + L"\" \"/from=" + here + L"\"" + (job.silent ? L" /S" : L""); STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{}; if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, t, &si, &pi)) return 1; return 0; } job.dir = from; Sleep(300); }
    if (job.dir.empty()) { HKEY k; wchar_t b[2048]; DWORD z = sizeof b; if (!RegOpenKeyExW(HKEY_CURRENT_USER, kKey, 0, KEY_READ, &k)) { if (!RegQueryValueExW(k, L"InstallLocation", nullptr, nullptr, reinterpret_cast<BYTE*>(b), &z) && b[0] && stillThere(b)) job.dir = b; RegCloseKey(k); } if (job.dir.empty()) job.dir = known(FOLDERID_LocalAppData) + L"\\Programs\\Core Engine"; }
    if (job.silent) { run(); if (job.state == 2 && !job.uninstall && job.launch) start(); return job.state == 2 ? 0 : 1; }
    ULONG_PTR gdi; GdiplusStartupInput in; GdiplusStartup(&gdi, &in, nullptr); if (HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(2), RT_RCDATA)) { const DWORD z = SizeofResource(nullptr, r); if (IStream* s = SHCreateMemStream(static_cast<const BYTE*>(LockResource(LoadResource(nullptr, r))), z)) picture = Image::FromStream(s); }
    WNDCLASSEXW c{sizeof c}; c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = L"CoreSetup"; c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); c.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassExW(&c); dpi = GetDpiForSystem() / 96.f; const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; RECT r{0, 0, LONG(704 * dpi), LONG(420 * dpi)}; AdjustWindowRectExForDpi(&r, style, FALSE, 0, UINT(dpi * 96)); const int w = r.right - r.left, h = r.bottom - r.top;
    wnd = CreateWindowExW(0, L"CoreSetup", job.uninstall ? T(L"Uninstall Core Engine", L"Core Engine eltávolítása") : T(L"Core Engine Setup", L"Core Engine telepítő"), style, (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, inst, nullptr); BOOL dark = TRUE; DwmSetWindowAttribute(wnd, 20, &dark, sizeof dark); ShowWindow(wnd, SW_SHOW); SetTimer(wnd, 1, 15, nullptr); MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (job.state == 2 && !job.uninstall && job.launch) start(); return 0;
}
