// CorePlayer: runs a game. Packaged games ship this program under the name of the game.
#include "app/app.h"
#include "app/game.h"
#include "base/file.h"
#include <windows.h>
#include <shellapi.h>
extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 621; __declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\"; }
extern "C" { __declspec(dllexport) DWORD NvOptimusEnablement = 1; __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1; }
using namespace core;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int n; PWSTR* v = CommandLineToArgvW(GetCommandLineW(), &n); AppDesc d; string dir, log; string shot; u32 frames = 120; bool full = false, windowed = false, remote = false; for (int i = 1; i < n; i++) { string s = narrow(v[i]); auto next = [&] { return i + 1 < n ? narrow(v[++i]) : string(); }; if (s == "--scene") d.scene = next(); else if (s == "--debug") d.debugLayer = true; else if (s == "--fullscreen") full = true; else if (s == "--windowed") windowed = true; else if (s == "--log") log = next(); else if (s == "--remote") remote = true; else if (s == "--shot") shot = next(); else if (s == "--frames") frames = u32(std::max(1, atoi(next().c_str()))); else if (s[0] != '-') dir = s; }
    string data = fs::executableDir() + "/data"; d.packaged = dir.empty() && fs::exists(data + "/project.json"); if (d.packaged) { d.remote = remote; /* finished games only listen to core-cli ctl when they are asked to */ dir = data; if (shot.empty()) d.scene.clear(); } if (dir.empty()) fatal("%s\n\nCorePlayer <project folder>", notTheGame().c_str()); if (!log.empty()) logToFile(log); Project p; string err; if (!loadProject(dir, p, err)) fatal("%s", err.c_str()); d.width = p.width; d.height = p.height; d.title = p.name; d.headless = !shot.empty(); // --shot file.png [--frames 120]: plays without a window, saves a picture and ends
    App app(d); if (!app.openProject(dir, err)) fatal("%s", err.c_str()); if (app.window && (full || (p.fullscreen && game::option("fullscreen").isNull())) && !windowed) app.window->setFullscreen(true); if (app.window && windowed) app.window->setFullscreen(false); /* what the player chose in the menu counts */ if (app.window) app.loadingCover(true); for (int quiet = 0; quiet < 4;) { /* what is loaded may ask for more */ if (!app.tick()) return 0; quiet = assets::pending() || app.streaming->busy() || !app.renderer->scene().accelReady() ? 0 : quiet + 1; } app.play(); app.loadingCover(false); if (!shot.empty()) { bool ok = false; app.settle(frames); app.screenshot(shot, true, [&](bool g) { ok = g; }); app.tick(1.f / 60); auto& s = app.renderer->stats(); CORE_INFO("%s: rendered at %ux%u for %ux%u, dlss=%d, rr=%d, %.0f fps", ok ? shot.c_str() : "no picture", s.renderW, s.renderH, s.displayW, s.displayH, int(s.dlss), int(s.rayReconstruction), app.fps); return ok ? 0 : 1; } while (app.tick()) {} return 0;
}
