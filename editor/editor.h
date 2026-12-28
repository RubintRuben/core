// Core Editor - state shared by its windows. main.cpp: start-up, menus. launcher.cpp: projects, build of a game, progress. viewport.cpp: 3D view, camera, gizmos.
// panels.cpp: hierarchy, inspector, console, project settings. browser.cpp: assets, thumbnails, import. widgets.cpp: theme and controls.
#pragma once
#include "app/app.h"
#include "app/game.h"
#include "assets/image.h"
#include "base/file.h"
#include "base/jobs.h"
#include "scene/components.h"
#include "ui/imgui_layer.h"
#include "ui/ui.h"
#include <mutex>

namespace core::editor {
namespace icon { // Segoe Fluent Icons / Segoe MDL2 Assets, both ship with Windows
inline constexpr const char *Play = "\ue768", *Pause = "\ue769", *Stop = "\ue71a", *Step = "\ue893", *Save = "\ue74e", *Undo = "\ue7a7", *Redo = "\ue7a6", *Folder = "\ue8b7", *FolderOpen = "\ue838", *Add = "\ue710", *Trash = "\ue74d", *Search = "\ue721", *Settings = "\ue713", *Camera = "\ue722", *Bulb = "\uea80", *Sun = "\ue706", *Sound = "\ue767", *Picture = "\ue8b9", *Document = "\ue8a5", *Cube = "\uf158", *Refresh = "\ue72c", *Right = "\ue76c", *Down = "\ue70d", *Close = "\ue711", *Eye = "\ue7b3", *Hidden = "\ued1a", *Warning = "\ue7ba", *Error = "\ue783", *Info = "\ue946", *Globe = "\ue774", *Move = "\ue7c2", *Rotate = "\ue7ad", *Scale = "\ue740", *Pointer = "\ue8b0", *Palette = "\ue790", *Code = "\ue943", *Copy = "\ue8c8", *Person = "\ue77b", *Film = "\ue8b2", *Snap = "\ue80a", *Package = "\ue7b8", *More = "\ue712", *Check = "\ue73e", *Link = "\ue71b", *Reset = "\ue777", *Locate = "\ue81d", *Empty = "\uea3a", *Up = "\ue74a", *Download = "\ue896", *Physics = "\ue9d9", *Cloud = "\ue753", *Drop = "\ueb42", *Star = "\ue735", *Layers = "\ue81e", *Car = "\ue804", *Walk = "\ue805", *Circle = "\uea3a", *Shape = "\ue9d2", *Speed = "\uec4a";
}
namespace color { // sRGB, 0xAABBGGRR as ImGui stores them
constexpr ImU32 rgb(u32 c, u32 a = 255) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16 | a << 24; }
constexpr u32 kAccent = 0xFF8B3D, kText = 0xE4E6EA, kDim = 0x8B919C, kX = 0xE5484D, kY = 0x6CBF4B, kZ = 0x4C8DFF, kWarn = 0xF2B84B, kError = 0xF0595E, kGood = 0x5CC98A;
}
enum class Tool : u8 { Select, Move, Rotate, Scale };
struct Config { vector<string> recent; string projectsDir; f32 cameraSpeed = 5, snapMove = .25f, snapRotate = 15, snapScale = .1f; bool snap = false, worldSpace = true, stats = false, icons = true, grid = true, byName = false; };
struct AssetEntry { string path, name, dir; const char* kind = ""; bool directory = false; u64 mtime = 0, size = 0; }; // path is relative to the project

class Editor : NoCopy {
public:
    Editor(App& a, bool keepSettings); ~Editor();
    void frame();      // draws everything; called inside App::tick
    void afterFrame(); // work that must not happen inside a frame: opening projects, building the game
    f32 updateButton(f32 right, f32 y, f32 h); f64 m_nextCheck = 0; bool m_updating = false; void requestOpen(string dir) { m_open = std::move(dir); app.opening = true; }

private:
    App& app; Config cfg; bool m_keep; string m_ini;
    // main.cpp
    void topBar(); void statusBar(); void dockSpace(); void shortcuts(); void popups(); void loadConfig(); void saveConfig(); void toast(string text, bool error = false, string openPath = {}); void drawToasts();
    void guard(std::function<void()> action); void prompt(string title, string value, string button, std::function<void(string)> done); void saveScene(bool as); void openSceneDialog(string path); void createMenu(Entity parent); void leavePlay(); void projectChanged(); string m_projectDir;
    struct Toast { string text, path; bool error; f64 until; }; vector<Toast> m_toasts; std::function<void()> m_guarded, m_later; bool m_askSave = false, m_layoutReset = false; struct { string title, value, button; std::function<void(string)> done; bool open = false; } m_prompt; string m_open;
    string m_newName = "My Game", m_newDir, m_launchError; bool m_showProject = false;
    // launcher.cpp
    struct Known { string dir; bool removable, sample; string name, engine; u64 time; }; vector<Known> m_known; f64 m_nextKnown = 0; string m_projectFilter, m_overProject, m_template = "starter"; vector<Template> m_templates; bool m_showNew = false; void launcher(); void newProject(); void findProjects(); void projectMenu(const Known& k); void askRename(const Known& k); void askDelete(const Known& k);
    struct Picture { rhi::Texture tex; u64 time = 0; f64 checked = -1; }; hash_map<string, Picture> m_pictures; ImTextureID picture(const string& file); void keepPreview(); f64 m_keepAt = 0;
    struct { string title, text, button; bool danger = false; std::function<void()> done; bool open = false; } m_ask; void ask(string title, string text, string button, bool danger, std::function<void()> done);
    void buildDialog(); void busyCard(); bool m_showBuild = false, m_builtOpen = false; string m_buildDir, m_buildFor; f64 m_opened = 0; f32 m_part = 0; int m_quiet = 0;
    // viewport.cpp
    void viewport(); void cameraControl(bool hovered, float2 size); void gizmo(float2 origin, float2 size); void overlays(float2 origin, float2 size); void pickResult(); void statsOverlay(float2 origin, float2 size); void viewToolbar(float2 origin, float2 size);
    enum class PickUse : u8 { None, Select, Toggle, Place, Material }; void pick(PickUse u, float2 px, string payload = {}, Json entity = {}); void place(const string& asset, const Json& entity, float3 position, bool onSurface); void focusSelection(); bool toScreen(float3 p, float2& out) const; void line3(float3 a, float3 b, ImU32 c, f32 thickness = 1.5f); void circle3(float3 c, float3 u, float3 v, f32 r, ImU32 col);
    Tool m_tool = Tool::Move; PickUse m_pickUse = PickUse::None; string m_pickPayload; Json m_pickEntity; mat4 m_viewMat; float2 m_viewPos, m_viewSize; f32 m_tanY = 1, m_tanX = 1; bool m_flying = false, m_gizmoActive = false, m_boxing = false, m_relock = false, m_viewHovered = false; float3 m_velocity; f32 m_focusDistance = 8; float2 m_boxStart; int m_sizeStable = 0; u32 m_wantW = 0, m_wantH = 0; f64 m_speedShown = 0;
    mat4 m_gizmoStart, m_gizmoNow; vector<std::pair<Entity, mat4>> m_gizmoTargets; i32 m_cursor[2] = {};
    // tools.cpp
    struct Box { float3 center, half, axis[3], start, dir; f32 grab = 0; int handle = -1; struct Target { Entity e; float3 position; Transform local; }; vector<Target> targets; } m_box; AABB localBounds(Entity root) const; bool scaleBox(const vector<Entity>& roots);
    void group(); void ungroup(); void hideSelected(); void showAll(); void dropToGround(); void resetTransform(int what); void align(int axis, int side); void nudge(); void keysWindow(); bool m_showKeys = false; string autosaveFile() const; void autosave(); void offerAutosave(); bool m_autosaved = false; f64 m_nextAutosave = 0;
    // panels.cpp
    void hierarchy(); void inspector(); void console(); void projectWindow(); void inspectEntity(Entity e); /* overview.cpp */ void inspectScene(); void createObject(const char* label, const char* name, Json components, f32 lift, float3 scale, Entity parent); void inspectTransform(Entity e); void inspectComponent(Entity e, u32 type); void inspectMaterial(const string& path); void inspectAsset(const string& path); void inspectModelMaterials(Entity e); void addComponentMenu(); const char* entityIcon(Entity e, ImU32& tint) const; void entityMenu(Entity e); void rebuildTree();
    bool drawField(const FieldInfo& f, const void* data, Json& out); bool assetField(const char* id, const char* kind, string& path); bool fields(const ComponentType& t, const void* data, const std::function<void(const FieldInfo&, const Json&)>& commit); void change(const string& label, const std::function<void()>& apply); vector<Entity> selectionRoots() const;
    struct Row { Entity e; u32 depth; bool children, open; }; vector<Row> m_rows; hash_map<u32, bool> m_openRows; u64 m_treeRevision = 0; f64 m_treeTime = 0; string m_filter; Entity m_renaming, m_lastClicked, m_scrollTo; string m_renameText; bool m_renameFocus = false, m_changing = false; Entity m_eulerEntity; float3 m_euler; vector<LogEntry> m_log; u64 m_logVersion = 0; bool m_showInfo = true, m_showWarn = true, m_showError = true; string m_logFilter, m_componentFilter, m_pickFilter; string m_materialDirty; Json m_clipboardComponent;
    // browser.cpp
    void browser(); void scanAssets(); ImTextureID thumbnail(const AssetEntry& a, bool& opaque); void openAsset(const AssetEntry& a); void assetMenu(const AssetEntry* a); void importDialog(); vector<string> importFiles(const vector<string>& files, const string& dir); void dropped(const vector<string>& files); string freeName(const string& dir, const string& base, const string& ext) const; void newMaterial(const string& dir, const MaterialDesc& d, const std::function<void(string)>& done); void selectAsset(const string& path) { m_asset = path; app.selection.clear(); }
    struct Shared { std::mutex mutex; vector<AssetEntry> files; bool scanning = false, fresh = false; vector<std::pair<string, Image>> thumbs; u32 thumbJobs = 0; u32 session = 0; }; std::shared_ptr<Shared> m_shared = std::make_shared<Shared>(); vector<AssetEntry> m_files; f64 m_nextScan = 0; hash_map<string, TextureAsset*> m_thumbs; string m_folder = "assets", m_asset, m_assetFilter; f32 m_tile = 92;
};

// widgets.cpp
void applyTheme(f32 dpi);
bool iconButton(const char* icon, const char* tip, bool active = false, bool enabled = true, ImU32 tint = 0);
bool accentButton(const char* label, ImVec2 size = {});
// Menus and lists. All with one look: high rounded rows, a column for icons and check marks. Use these instead of the ImGui ones
bool beginMenu(const char* label, const char* icon = "", bool enabled = true); void endMenu();
bool menuItem(const char* label, const char* keys = nullptr, bool on = false, bool enabled = true, const char* icon = ""); bool menuItem(const char* label, const char* keys, bool* on, bool enabled = true);
bool beginPopup(const char* id); bool beginContextItem(const char* id); bool beginContextWindow(const char* id, ImGuiPopupFlags flags); void endPopup();
bool beginCombo(const char* id, const char* preview); bool option(const char* label, bool on = false); void heading(const char* label); void endCombo(); // drop-down list
bool listRow(const char* label, bool on = false, const char* icon = nullptr, const char* note = nullptr); // row of a searchable list
bool checkbox(const char* id, bool* on);
bool slider(const char* icon, const char* label, f32* v, f32 lo, f32 hi, const char* format, u32 from, u32 to); // name and value above a coloured track; Ctrl + click types a number
bool segments(const char* id, const char* const* names, int count, int& now); // one of a few
bool searchBox(const char* id, string& text, const char* hint, f32 width = -1);
bool inputText(const char* id, string& text, const char* hint = nullptr, ImGuiInputTextFlags flags = 0);
bool dragVector(const char* id, f32* v, int n, f32 speed, f32 lo, f32 hi, const char* format); // coloured x, y, z
void propertyLabel(const char* label, const char* tip = nullptr); // left column of a property table, moves on to the right one
bool beginProperties(const char* id); void endProperties();
bool sectionHeader(const char* icon, const char* label, bool* open, bool menu, bool* menuClicked, u32 tint = 0); // component headers
string pretty(string_view camelCase); // "castShadows" -> "Cast shadows"
bool matches(string_view text, string_view filter); // case-insensitive
f32 px(f32 v);       // design units to pixels
void logo(ImDrawList* d, ImVec2 center, f32 radius); // main.cpp
float4 toSrgb(float4 c); float4 toLinear(float4 c);
Image materialPreview(const MaterialDesc& d, u32 size); Image modelPreview(const string& path, u32 size); // CPU-made thumbnails
} // namespace core::editor
