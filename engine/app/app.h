// Core Engine - the application: owns window, world, renderer, physics, audio and the frame loop. Editor, player and tools all run this class.
#pragma once
#include "app/project.h"
#include <map>
#include "platform/platform.h"
#include "base/file.h"
#include "physics/physics.h"
#include "nav/nav.h"
#include "scene/streaming.h"
#include "scene/timeline.h"
#include "audio/audio.h"

namespace core {
inline constexpr u32 kLauncherW = 1080, kLauncherH = 700;
struct AppDesc { bool launcher = false; /* the editor without a project: a small window */  string project, scene; bool headless = false, editor = false, packaged = false, debugLayer = false, gpuValidation = false, remote = true; u32 width = 0, height = 0; string title = "Core Engine"; };
struct Change { u32 id, parent; Json before, after; }; // null = entity does not exist
struct HistoryStep { string label; vector<Change> changes; u64 mergeKey = 0; };

class CORE_API App : NoCopy {
public:
    enum class Mode : u8 { Edit, Play, Pause };
    explicit App(const AppDesc& d); ~App();
    bool openProject(string_view dir, string& error); void closeProject(); bool hasProject() const { return !project.dir.empty(); }
    bool openScene(string_view path, string* error = nullptr); void loadUnsaved(const string& path, const Json& scene); bool saveScene(string_view path = {}); void newScene();
    bool tick(f32 fixedDt = 0); // one frame; false = the application should close. fixedDt > 0 ignores the clock (tools, tests)
    void settle(u32 frames, f32 dt = 1.f / 60, u32 maxFrames = 20000); // runs until everything is loaded and built, then `frames` more

    void play(); void pause(bool on); void stop(); void step() { m_step = true; } Mode mode() const { return m_mode; } bool simulating() const { return m_mode != Mode::Edit; }
    bool buildGame(string* log = nullptr); void reloadGame(bool force = false); // recompiles changed code and reloads the module
    bool package(string_view outDir, string& error); struct Built { string dir; u64 bytes = 0, zip = 0; f32 seconds = 0; std::map<string, u64> parts; vector<string> left; /* files of the project that nothing names */ } built; // the last one
    struct Busy { string title, what; f32 part = 0; bool on = false, stop = false; } busy; /* what report() told last; stop: the user wants to end it */
    bool report(const string& title, const string& what, f32 part); /* false: cancelled */ bool compile(const string& title, f32 from, f32 to); void endReport() { busy = {}; } std::function<void(const string&, const string&, f32)> onReport; // how far long work is; see progress.cpp
    bool loading(f32& part, string& what); void loadingCover(bool start); u32 accent = 0xFFFFFFFF;
    using Reply = std::function<void(Json)>; void command(const Json& c, Reply reply); // remote API, see commands.cpp
    void screenshot(string_view path, bool window, std::function<void(bool)> done); // window: with user interface

    // ---- editing with undo ----
    vector<Entity> selection; void select(vector<Entity> e); bool selected(Entity e) const;
    void beginEdit(string label, vector<Entity> targets, u64 mergeKey = 0); void endEdit(vector<Entity> created = {}); bool editing() const { return m_editing; }
    void undo(); void redo(); bool canUndo() const { return !m_undo.empty(); } bool canRedo() const { return !m_redo.empty(); } string undoLabel() const { return m_undo.empty() ? "" : m_undo.back().label; } string redoLabel() const { return m_redo.empty() ? "" : m_redo.back().label; }
    void deleteEntities(vector<Entity> e); vector<Entity> duplicate(vector<Entity> e); Entity createEntity(const Json& j, Entity parent = {}); bool modified() const { return m_savedRevision != m_editRevision; }
    void focus(Entity e); Entity activeCamera(); View cameraView();

    Project project; World world; std::unique_ptr<Window> window; std::unique_ptr<Renderer> renderer; std::unique_ptr<Physics> physics; std::unique_ptr<Nav> nav; std::unique_ptr<Audio> audio; std::unique_ptr<Streaming> streaming; Timelines timelines; GameModule game;
    View editView; float2 viewOrigin; u32 viewW = 0, viewH = 0; bool gameFocus = true; // set by the editor every frame
    u32 vramLimitMB = 0; /* pretend that the graphics card has only this much */ u64 trimMemory(f32 idle = 0, u64 want = ~0ull); // unloads models and textures that nothing in the scene uses; returns bytes. Happens by itself when the graphics card is nearly full
    std::function<void()> onUi; string scenePath, m_lightOf = "?"; f32 gameTime = 0, timeScale = 1, fps = 0, cpuMs = 0, worstMs = 0; /* longest frame since stats {reset} */ bool quitRequested = false, opening = false; /* a project is about to be opened: remote commands wait */ f32 shake = 0, shakeLeft = 0, shakeTotal = 1; void cut() { m_cut = true; } string pendingScene; bool pendingStop = false; /* both happen at the end of the simulation step, never inside game code */ AppDesc desc; View lastView; bool showGrid = true;
private:
    void swapWorld(const Json& scene, string path, f32 time, const std::function<void()>& before, const std::function<void()>& after, bool restored); void startServices(); void updateServices(bool leaving = false); void applyVolumes(); float3 viewer(); Entity m_lastCamera; // see services.cpp
    u64 m_issuesSeen = 0; bool m_inSequence = false; void manageMemory(); f64 m_memoryNext = 0; bool m_memoryWarned = false; u32 m_autoLimit = 0; void simulate(f32 dt); void pollRemote(); void takeProjectFile(); void hotReload(); void renderFrame(f32 dt); void drawCover(f32 dt); void drawLight(); f32 m_cover = 0, m_coverPart = 0; f64 m_coverEnd = 0; int m_coverQuiet = 0; bool m_covered = false, m_switching = false; u32 m_loadMost = 0; void apply(const HistoryStep& s, bool undo); bool initialised = false;
    struct Capture { string path; bool window; std::function<void(bool)> done; }; vector<Capture> m_captures; vector<std::function<bool()>> m_deferred; struct RemoteServer; std::unique_ptr<RemoteServer> m_remote; rhi::Texture m_frame;
    Mode m_mode = Mode::Edit; Json m_snapshot; string m_snapshotScene; bool m_step = false, m_editing = false; f64 m_behind = 0, m_last = 0, m_nextCheck = 0, m_checkUntil = 0; fs::Watcher m_watcher; u64 m_sceneTime = 0, m_projectTime = 0; /* of the files as they were read or written */ f32 m_accumulator = 0; HistoryStep m_edit; vector<HistoryStep> m_undo, m_redo; u64 m_editRevision = 0, m_savedRevision = 0; u64 m_gameTime = 0; std::atomic<int> m_buildState{0}; std::unique_ptr<std::thread> m_builder; bool m_cut = true;
    friend struct Commands;
};
CORE_API App* app(); // the running application
// JSON, or the short form: name [main argument] [key=value ...], several separated by ; or line ends. Values are JSON, 1,2,3 or plain text; a.b=1 nests,
// and a key that starts with a capital letter is a component: set Lamp Light.intensity=900 position=0,3,0
CORE_API Json parseCommand(string_view text, string* error = nullptr);
} // namespace core
