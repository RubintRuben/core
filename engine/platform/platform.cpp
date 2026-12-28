#include "platform/platform.h"
#include "base/file.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <xinput.h>
#include <wrl/client.h>
#include <atomic>
#include <thread>
#pragma comment(lib, "dwmapi.lib")

namespace core {
namespace input {
static struct { bool raw[256] = {}, now[256] = {}, before[256] = {}, hit[256] = {}, tap[256] = {}, again[256] = {}, edge[256] = {}, repeat[256] = {}; string text, textNow; u32 high = 0; float2 delta, accum, pos, posRaw; f32 wheel = 0, wheelAccum = 0; Gamepad pad; bool lock = false, active = true; u32 padRetry = 0; } s;
bool down(Key k) { return s.now[u8(k)]; } bool pressed(Key k) { return s.edge[u8(k)]; } bool repeated(Key k) { return s.repeat[u8(k)]; } const string& typed() { return s.textNow; } bool released(Key k) { return !s.now[u8(k)] && s.before[u8(k)]; }
float2 mouseDelta() { return s.delta; } float2 mousePosition() { return s.pos; } f32 wheel() { return s.wheel; } const Gamepad& gamepad() { return s.pad; } bool down(PadButton b) { return s.pad.buttons & u16(b); } bool pressed(PadButton b) { return (s.pad.buttons & u16(b)) && !(s.pad.previous & u16(b)); }
static bool moveActions(float2& v); float2 moveAxis() { float2 v; if (moveActions(v)) return v; if (down(Key::W) || down(Key::Up)) v.y += 1; if (down(Key::S) || down(Key::Down)) v.y -= 1; if (down(Key::D) || down(Key::Right)) v.x += 1; if (down(Key::A) || down(Key::Left)) v.x -= 1; v = v + s.pad.left; f32 l = length(v); return l > 1 ? v * (1 / l) : v; }
struct Code { u8 kind; u16 code; f32 sign; }; struct Action { string keys; vector<Code> codes; f32 now = 0, before = 0; }; static hash_map<string, Action> s_actions; static const std::pair<const char*, u16> kNames[] = {{"MouseLeft", 1}, {"MouseRight", 2}, {"MouseMiddle", 4}, {"Mouse4", 5}, {"Mouse5", 6}, {"Backspace", 8}, {"Tab", 9}, {"Enter", 13}, {"Shift", 16}, {"Ctrl", 17}, {"Alt", 18}, {"Escape", 27}, {"Space", 32}, {"PageUp", 33}, {"PageDown", 34}, {"End", 35}, {"Home", 36}, {"Left", 37}, {"Up", 38}, {"Right", 39}, {"Down", 40}, {"Insert", 45}, {"Delete", 46},
    {"CapsLock", 0x14}, {"Pause", 0x13}, {"NumpadEnter", 0x0E}, {"PrintScreen", 0x2C}, {"LeftWin", 0x5B}, {"RightWin", 0x5C}, {"Menu", 0x5D}, {"NumLock", 0x90}, {"ScrollLock", 0x91}, {"Numpad0", 0x60}, {"Numpad1", 0x61}, {"Numpad2", 0x62}, {"Numpad3", 0x63}, {"Numpad4", 0x64}, {"Numpad5", 0x65}, {"Numpad6", 0x66}, {"Numpad7", 0x67}, {"Numpad8", 0x68}, {"Numpad9", 0x69}, {"NumpadMultiply", 0x6A}, {"NumpadAdd", 0x6B}, {"NumpadSeparator", 0x6C}, {"NumpadSubtract", 0x6D}, {"NumpadDecimal", 0x6E}, {"NumpadDivide", 0x6F},
    {"LeftShift", 0xA0}, {"RightShift", 0xA1}, {"LeftCtrl", 0xA2}, {"RightCtrl", 0xA3}, {"LeftAlt", 0xA4}, {"RightAlt", 0xA5}, {"Semicolon", 0xBA}, {"Equals", 0xBB}, {"Comma", 0xBC}, {"Minus", 0xBD}, {"Period", 0xBE}, {"Slash", 0xBF}, {"Grave", 0xC0}, {"LeftBracket", 0xDB}, {"Backslash", 0xDC}, {"RightBracket", 0xDD}, {"Quote", 0xDE}, {"Oem8", 0xDF}, {"Oem102", 0xE2}};
Key key(string_view n) { if (n.size() == 1 && isalnum(u8(n[0]))) return Key(toupper(n[0])); const string l = toLower(string(n)); if (l.size() > 1 && l.size() <= 3 && l[0] == 'f' && isdigit(u8(l[1]))) { const int f = atoi(l.c_str() + 1); return Key(f >= 1 && f <= 24 ? 0x6F + f : 0); } for (auto& [k, c] : kNames) if (toLower(k) == l) return Key(c); return Key(0); }
string keyName(Key k) { const int c = int(k); if (isupper(c) || isdigit(c)) return string(1, char(c)); if (c >= 0x70 && c <= 0x87) return "F" + std::to_string(c - 0x6F); for (auto& [n, q] : kNames) if (q == c) return n; return ""; }
static const std::pair<const char*, u16> kPad[] = {{"PadUp", 1}, {"PadDown", 2}, {"PadLeft", 4}, {"PadRight", 8}, {"PadStart", 16}, {"PadBack", 32}, {"PadL3", 64}, {"PadR3", 128}, {"PadLB", 256}, {"PadRB", 512}, {"PadA", 0x1000}, {"PadB", 0x2000}, {"PadX", 0x4000}, {"PadY", 0x8000}}; static const char* kAxes[] = {"PadLX", "PadLY", "PadRX", "PadRY", "PadLT", "PadRT", "MouseX", "MouseY", "WheelUp", "WheelDown"};
static f32 axisOf(u16 i) { switch (i) { case 0: return s.pad.left.x; case 1: return s.pad.left.y; case 2: return s.pad.right.x; case 3: return s.pad.right.y; case 4: return s.pad.leftTrigger; case 5: return s.pad.rightTrigger; case 6: return s.delta.x; case 7: return s.delta.y; case 8: return max(s.wheel, 0.f); default: return max(-s.wheel, 0.f); } }
static bool moveActions(float2& v) { f32 k[4]; static const char* names[] = {"forward", "back", "right", "left"}; for (int i = 0; i < 4; i++) { auto it = s_actions.find(names[i]); if (it == s_actions.end()) return false; k[i] = max(it->second.now, 0.f); } v = float2(k[2] - k[3], k[0] - k[1]) + s.pad.left; const f32 l = length(v); if (l > 1) v = v * (1 / l); return true; }
void unbind() { s_actions.clear(); } string binding(string_view a) { auto it = s_actions.find(string(a)); return it == s_actions.end() ? "" : it->second.keys; }
void bind(string_view a, string_view keys) {
    Action& x = s_actions[string(a)]; x.keys = keys; x.codes.clear(); size_t i = 0; while (i < keys.size()) { while (i < keys.size() && strchr(" ,", keys[i])) i++; size_t e = i; while (e < keys.size() && !strchr(" ,", keys[e])) e++; if (e == i) break; string k(keys.substr(i, e - i)); i = e; f32 sign = 1; if (k.size() > 1 && (k[0] == '-' || k[0] == '+')) { if (k[0] == '-') sign = -1; k.erase(0, 1); } const string l = toLower(k); bool ok = false; auto add = [&](u8 kind, u16 c) { x.codes.push_back({kind, c, sign}); ok = true; };
        if (const Key q = key(k); q != Key(0)) add(0, u16(q)); for (auto& [n, c] : kPad) if (!ok && toLower(n) == l) add(1, c); for (u16 q = 0; q < 10; q++) if (!ok && toLower(kAxes[q]) == l) add(2, q); if (!ok) CORE_WARN("input: no key is called '%s'", k.c_str()); }
}
static void updateActions() { for (auto& [n, a] : s_actions) { a.before = a.now; f32 v = 0; bool mouse = false; for (auto& c : a.codes) { const f32 x = c.kind == 0 ? f32(s.now[c.code & 255]) : c.kind == 1 ? f32((s.pad.buttons & c.code) != 0) : axisOf(c.code); mouse |= c.kind == 2 && c.code >= 6; v += x * c.sign; } a.now = mouse ? v : clamp(v, -1.f, 1.f); } }
static const Action* action(string_view a) { auto it = s_actions.find(string(a)); if (it != s_actions.end()) return &it->second; s_actions[string(a)] = {}; CORE_WARN("input: no action is called '%s'", string(a).c_str()); return nullptr; }
bool down(string_view n) { auto* a = action(n); return a && a->now > .5f; } bool pressed(string_view n) { auto* a = action(n); return a && a->now > .5f && a->before <= .5f; } bool released(string_view n) { auto* a = action(n); return a && a->now <= .5f && a->before > .5f; } f32 value(string_view n) { auto* a = action(n); return a ? a->now : 0; }
string listen() { for (int k = 1; k < 256; k++) if (pressed(Key(k))) if (string n = keyName(Key(k)); !n.empty()) return n; /* Shift comes before LeftShift, which is what one wants */ for (auto& [n, c] : kPad) if (pressed(PadButton(c))) return n; if (s.pad.leftTrigger > .6f) return "PadLT"; if (s.pad.rightTrigger > .6f) return "PadRT"; return s.wheel > 0 ? "WheelUp" : s.wheel < 0 ? "WheelDown" : ""; }
void lockCursor(bool on) { s.lock = on; } bool cursorLocked() { return s.lock; }
void rumble(f32 lo, f32 hi) { XINPUT_VIBRATION v{WORD(saturate(lo) * 65535), WORD(saturate(hi) * 65535)}; if (s.pad.connected) XInputSetState(0, &v); }
void onKey(u32 vk, bool d) { if (vk < 256) { if (d) { if (!s.raw[vk]) s.tap[vk] = true; s.hit[vk] = s.again[vk] = true; } s.raw[vk] = d; } } void inject(Key k, bool d) { onKey(u32(k), d); const u32 c = u32(k); if (c >= 0xA0 && c <= 0xA5) onKey(0x10 + (c - 0xA0) / 2, d); }
void onChar(u32 c) { if (c >= 0xD800 && c < 0xDC00) { s.high = c; return; } if (c >= 0xDC00 && c < 0xE000) { if (!s.high) return; c = 0x10000 + ((s.high - 0xD800) << 10) + (c - 0xDC00); } s.high = 0; if (c < 32 || c == 127) return; if (c < 0x80) s.text += char(c); else if (c < 0x800) { s.text += char(0xC0 | c >> 6); s.text += char(0x80 | (c & 63)); } else if (c < 0x10000) { s.text += char(0xE0 | c >> 12); s.text += char(0x80 | (c >> 6 & 63)); s.text += char(0x80 | (c & 63)); } else { s.text += char(0xF0 | c >> 18); s.text += char(0x80 | (c >> 12 & 63)); s.text += char(0x80 | (c >> 6 & 63)); s.text += char(0x80 | (c & 63)); } }
void injectText(string_view t) { s.text += t; } void injectMouse(float2 d) { s.accum = s.accum + d; }
void onMouseRaw(f32 x, f32 y) { s.accum = s.accum + float2(x, y); } void onWheel(f32 d) { s.wheelAccum += d; } void onMouseMove(f32 x, f32 y) { s.posRaw = {x, y}; }
void reset() { for (auto& b : s.raw) b = false; for (auto& b : s.hit) b = false; for (auto& b : s.tap) b = false; for (auto& b : s.again) b = false; s.text.clear(); s.lock = false; rumble(0, 0); }
void newFrame(bool active, float2 origin, float2) {
    memcpy(s.before, s.now, sizeof s.now); for (int i = 0; i < 256; i++) { s.now[i] = active && (s.raw[i] || s.hit[i]); s.edge[i] = active && s.tap[i]; s.repeat[i] = active && s.again[i]; s.hit[i] = s.tap[i] = s.again[i] = false; } s.textNow = active ? s.text : string(); s.text.clear(); s.delta = active ? s.accum : float2(); s.accum = {}; s.wheel = active ? s.wheelAccum : 0; s.wheelAccum = 0; s.pos = s.posRaw - origin; s.pad.previous = s.pad.buttons;
    if (s.pad.connected || s.padRetry-- == 0) { XINPUT_STATE x{}; s.pad.connected = XInputGetState(0, &x) == ERROR_SUCCESS; s.padRetry = 120; auto stick = [](SHORT a, SHORT b, f32 dead) { float2 v{f32(a) / 32767, f32(b) / 32767}; f32 l = length(v); return l < dead ? float2() : v * (min((l - dead) / (1 - dead), 1.f) / l); }; DWORD front = 0; GetWindowThreadProcessId(GetForegroundWindow(), &front); /* a pad has no window: whoever plays something else in front must not steer this game */ if (s.pad.connected && active && front == GetCurrentProcessId()) { s.pad.left = stick(x.Gamepad.sThumbLX, x.Gamepad.sThumbLY, .24f); s.pad.right = stick(x.Gamepad.sThumbRX, x.Gamepad.sThumbRY, .26f); s.pad.leftTrigger = x.Gamepad.bLeftTrigger / 255.f; s.pad.rightTrigger = x.Gamepad.bRightTrigger / 255.f; s.pad.buttons = x.Gamepad.wButtons; } else { s.pad.left = s.pad.right = {}; s.pad.leftTrigger = s.pad.rightTrigger = 0; s.pad.buttons = 0; } }
    updateActions();
}
} // namespace input

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams)); auto* win = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA)); return win ? win->message(h, m, w, l) : DefWindowProcW(h, m, w, l); }
Window::Window(const WindowDesc& d) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); WNDCLASSEXW wc{sizeof wc}; wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = wndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = CreateSolidBrush(RGB(20, 21, 24)); wc.lpszClassName = L"CoreEngineWindow"; wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); RegisterClassExW(&wc);
    f32 s = f32(GetDpiForSystem()) / 96; RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0); RECT r{0, 0, LONG(d.width * s), LONG(d.height * s)}; AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForSystem()); int w = min(int(r.right - r.left), int(wa.right - wa.left)), h = min(int(r.bottom - r.top), int(wa.bottom - wa.top)), x = wa.left + (wa.right - wa.left - w) / 2, y = wa.top + (wa.bottom - wa.top - h) / 2;
    m_hwnd = CreateWindowExW(0, L"CoreEngineWindow", widen(d.title).c_str(), WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, wc.hInstance, this); CORE_CHECK(m_hwnd, "cannot create a window"); HWND hw = HWND(m_hwnd); BOOL dark = TRUE; DwmSetWindowAttribute(hw, 20, &dark, sizeof dark); COLORREF cap = RGB(20, 21, 24); DwmSetWindowAttribute(hw, 35, &cap, sizeof cap); DwmSetWindowAttribute(hw, 34, &cap, sizeof cap); // dark caption without a border
    RAWINPUTDEVICE rid{1, 2, 0, hw}; RegisterRawInputDevices(&rid, 1, sizeof rid); DragAcceptFiles(hw, TRUE); if (d.visible) ShowWindow(hw, d.maximized ? SW_MAXIMIZE : SW_SHOW); RECT c; GetClientRect(hw, &c); m_w = max(LONG(1), c.right); m_h = max(LONG(1), c.bottom); if (d.fullscreen) setFullscreen(true);
}
Window::~Window() { if (m_hwnd) { SetWindowLongPtrW(HWND(m_hwnd), GWLP_USERDATA, 0); DestroyWindow(HWND(m_hwnd)); } }
void Window::setSize(u32 w, u32 h) {
    HWND q = HWND(m_hwnd); if (m_fullscreen) setFullscreen(false); if (IsZoomed(q)) ShowWindow(q, SW_RESTORE); MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(q, MONITOR_DEFAULTTONEAREST), &mi); const RECT& a = mi.rcWork; const f32 s = dpiScale(); RECT r{0, 0, LONG(f32(w) * s), LONG(f32(h) * s)}; AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(q));
    const int x = min(int(r.right - r.left), int(a.right - a.left)), y = min(int(r.bottom - r.top), int(a.bottom - a.top)); SetWindowPos(q, nullptr, a.left + (a.right - a.left - x) / 2, a.top + (a.bottom - a.top - y) / 2, x, y, SWP_NOZORDER);
}
void Window::maximize() { ShowWindow(HWND(m_hwnd), SW_MAXIMIZE); } bool Window::maximized() const { return IsZoomed(HWND(m_hwnd)); }
void Window::show() { ShowWindow(HWND(m_hwnd), SW_SHOW); }
bool Window::pump() {
    MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) m_open = false; TranslateMessage(&m); DispatchMessageW(&m); }
    static bool hidden = false; bool want = input::cursorLocked() && focused(); if (want) { RECT r; GetClientRect(HWND(m_hwnd), &r); MapWindowPoints(HWND(m_hwnd), nullptr, reinterpret_cast<POINT*>(&r), 2); POINT c{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; RECT one{c.x, c.y, c.x + 1, c.y + 1}; ClipCursor(&one); } if (want != hidden) { ShowCursor(!want); if (!want) ClipCursor(nullptr); hidden = want; } return m_open;
}
bool Window::focused() const { return GetForegroundWindow() == HWND(m_hwnd); }
f32 Window::dpiScale() const { return f32(GetDpiForWindow(HWND(m_hwnd))) / 96; }
void Window::setTitle(string_view t) { SetWindowTextW(HWND(m_hwnd), widen(t).c_str()); }
void Window::setFullscreen(bool on) {
    HWND h = HWND(m_hwnd); if (on == m_fullscreen) return; m_fullscreen = on; if (on) { RECT r; GetWindowRect(h, &r); m_saved[0] = r.left; m_saved[1] = r.top; m_saved[2] = r.right - r.left; m_saved[3] = r.bottom - r.top; m_saved[4] = IsZoomed(h); MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi); SetWindowLongPtrW(h, GWL_STYLE, WS_POPUP | WS_VISIBLE); SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED); }
    else { SetWindowLongPtrW(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE); SetWindowPos(h, nullptr, m_saved[0], m_saved[1], m_saved[2], m_saved[3], SWP_FRAMECHANGED | SWP_NOZORDER); if (m_saved[4]) ShowWindow(h, SW_MAXIMIZE); }
}
// Windows tells Shift, Ctrl, Alt and Enter without the side, and the numbers of the numpad as arrows while Num Lock is off
static void keys(u32 vk, i64 l, bool d) {
    const bool ext = l & (1 << 24); const u32 scan = (l >> 16) & 255; input::onKey(vk, d);
    if (vk == VK_SHIFT) { const u32 side = MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX); input::onKey(side ? side : VK_LSHIFT, d); if (!d) for (u32 q : {VK_LSHIFT, VK_RSHIFT}) { const bool held = GetKeyState(int(q)) & 0x8000; if (!held) input::onKey(q, false); else input::onKey(VK_SHIFT, true); } }
    else if (vk == VK_CONTROL) { input::onKey(ext ? VK_RCONTROL : VK_LCONTROL, d); if (!d && (GetKeyState(ext ? VK_LCONTROL : VK_RCONTROL) & 0x8000)) input::onKey(VK_CONTROL, true); } else if (vk == VK_MENU) { input::onKey(ext ? VK_RMENU : VK_LMENU, d); if (!d && (GetKeyState(ext ? VK_LMENU : VK_RMENU) & 0x8000)) input::onKey(VK_MENU, true); } else if (vk == VK_RETURN && ext) input::onKey(u32(Key::NumpadEnter), d);
    else if (!ext && scan >= 0x47 && scan <= 0x53 && scan != 0x4A && scan != 0x4E) { static const u8 pad[] = {7, 8, 9, 0, 4, 5, 6, 0, 1, 2, 3, 0}; const u32 q = scan == 0x53 ? VK_DECIMAL : VK_NUMPAD0 + (scan == 0x52 ? 0 : pad[scan - 0x47]); if (q != vk) input::onKey(q, d); }
}
static void letGo(u64 w) { if (!(w & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2))) ReleaseCapture(); }
i64 Window::message(void* hw, u32 m, u64 w, i64 l) {
    HWND h = HWND(hw); if (hook && hook(hw, m, w, l) && m != WM_SETCURSOR) return 1;
    switch (m) {
    case WM_CLOSE: if (!onClose || onClose()) m_open = false; return 0; case WM_SIZE: m_minimized = w == SIZE_MINIMIZED; if (!m_minimized) { m_w = max(1, int(LOWORD(l))); m_h = max(1, int(HIWORD(l))); } return 0; case WM_ERASEBKGND: return 1;
    case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {640, 400}; return 0; case WM_DPICHANGED: { RECT* r = reinterpret_cast<RECT*>(l); SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_SYSKEYDOWN: case WM_KEYDOWN: keys(u32(w), l, true); if (m == WM_SYSKEYDOWN && w == VK_RETURN) { if (!(l & (1 << 30))) setFullscreen(!m_fullscreen); return 0; } if (m == WM_SYSKEYDOWN && w == VK_F4) break; return 0; case WM_SYSKEYUP: case WM_KEYUP: if (w == VK_SNAPSHOT) input::onKey(VK_SNAPSHOT, true); keys(u32(w), l, false); return 0; case WM_CHAR: input::onChar(u32(w)); return 0; case WM_SYSCOMMAND: if ((w & 0xFFF0) == SC_KEYMENU) return 0; break;
    case WM_LBUTTONDOWN: SetCapture(h); input::onKey(1, true); return 0; case WM_LBUTTONUP: letGo(w); input::onKey(1, false); return 0; case WM_RBUTTONDOWN: SetCapture(h); input::onKey(2, true); return 0; case WM_RBUTTONUP: letGo(w); input::onKey(2, false); return 0; case WM_MBUTTONDOWN: SetCapture(h); input::onKey(4, true); return 0; case WM_MBUTTONUP: letGo(w); input::onKey(4, false); return 0;
    case WM_XBUTTONDOWN: SetCapture(h); input::onKey(GET_XBUTTON_WPARAM(w) == 1 ? 5 : 6, true); return TRUE; case WM_XBUTTONUP: letGo(w); input::onKey(GET_XBUTTON_WPARAM(w) == 1 ? 5 : 6, false); return TRUE; case WM_MOUSEWHEEL: input::onWheel(f32(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA); return 0; case WM_MOUSEMOVE: input::onMouseMove(f32(GET_X_LPARAM(l)), f32(GET_Y_LPARAM(l))); return 0;
    case WM_INPUT: { RAWINPUT r; UINT n = sizeof r; if (GetRawInputData(HRAWINPUT(l), RID_INPUT, &r, &n, sizeof(RAWINPUTHEADER)) != UINT(-1) && r.header.dwType == RIM_TYPEMOUSE) { static float2 last{-1, -1}; const float2 q{f32(r.data.mouse.lLastX), f32(r.data.mouse.lLastY)}; if (!(r.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) input::onMouseRaw(q.x, q.y); else { /* remote desktops and tablets tell a place, 0..65535 over the screen */ const float2 at = q * float2(GetSystemMetrics(SM_CXSCREEN) / 65535.f, GetSystemMetrics(SM_CYSCREEN) / 65535.f); if (last.x >= 0) input::onMouseRaw(at.x - last.x, at.y - last.y); last = at; } } break; }
    case WM_KILLFOCUS: for (u32 i = 0; i < 256; i++) input::onKey(i, false); break;
    case WM_DROPFILES: { HDROP d = HDROP(w); vector<string> f; for (UINT i = 0, n = DragQueryFileW(d, UINT(-1), nullptr, 0); i < n; i++) { wchar_t b[1024]; DragQueryFileW(d, i, b, 1024); f.push_back(fs::normalize(narrow(b))); } POINT p; DragQueryPoint(d, &p); input::onMouseMove(f32(p.x), f32(p.y)); DragFinish(d); if (onDrop) onDrop(f); return 0; }
    } return DefWindowProcW(h, m, w, l);
}
// The windows of Explorer need a thread of the right kind (STA). The main thread belongs to the other kind since the sound was started, and a dialog on it never appears and never ends.
// So they get a thread of their own, and the program goes on drawing until somebody has chosen
static std::function<void()> s_meanwhile; void whileWaiting(std::function<void()> f) { s_meanwhile = std::move(f); }
template <class F> static void onOwnThread(F&& f) {
    std::atomic<bool> done{false}; const DWORD me = GetCurrentThreadId(); std::thread t([&] { const HRESULT ok = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); f(); if (SUCCEEDED(ok)) CoUninitialize(); done = true; PostThreadMessageW(me, WM_NULL, 0, 0); });
    while (!done) { if (s_meanwhile) { s_meanwhile(); continue; } MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } if (!done) MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT); } t.join();
}
static string dialog(void* hwnd, const char* title, const vector<std::pair<string, string>>& filters, bool folder, string_view startIn = {}) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> d; if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return {}; DWORD o; d->GetOptions(&o); d->SetOptions(o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0)); d->SetTitle(widen(title).c_str());
    if (!startIn.empty()) { std::wstring w = widen(startIn); for (auto& c : w) if (c == L'/') c = L'\\'; Microsoft::WRL::ComPtr<IShellItem> at; if (SUCCEEDED(SHCreateItemFromParsingName(w.c_str(), nullptr, IID_PPV_ARGS(&at)))) d->SetFolder(at.Get()); }
    vector<std::wstring> keep; vector<COMDLG_FILTERSPEC> spec; keep.reserve(filters.size() * 2); for (auto& [n, p] : filters) { keep.push_back(widen(n)); keep.push_back(widen(p)); spec.push_back({keep[keep.size() - 2].c_str(), keep.back().c_str()}); } if (!spec.empty()) d->SetFileTypes(UINT(spec.size()), spec.data()); if (FAILED(d->Show(HWND(hwnd)))) return {}; Microsoft::WRL::ComPtr<IShellItem> i; if (FAILED(d->GetResult(&i))) return {}; PWSTR p = nullptr; i->GetDisplayName(SIGDN_FILESYSPATH, &p); string r = p ? fs::normalize(narrow(p)) : ""; CoTaskMemFree(p); return r;
}
string openFileDialog(void* h, const char* t, const vector<std::pair<string, string>>& f) { string r; onOwnThread([&] { r = dialog(h, t, f, false); }); if (h) SetForegroundWindow(HWND(h)); return r; }
string openFolderDialog(void* h, const char* t, string_view s) { string r; onOwnThread([&] { r = dialog(h, t, {}, true, s); }); if (h) SetForegroundWindow(HWND(h)); return r; }
void openInShell(string_view p) { std::wstring w = widen(p); for (auto& c : w) if (c == L'/') c = L'\\'; std::thread([w] { const HRESULT ok = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL); if (SUCCEEDED(ok)) CoUninitialize(); }).detach(); }
} // namespace core
