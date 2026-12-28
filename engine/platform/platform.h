// Core Engine - window and input.
#pragma once
#include "base/math.h"

namespace core {
enum class Key : u8 { // Windows virtual key codes; letters and digits are their ASCII codes: Key('W')
    MouseLeft = 0x01, MouseRight = 0x02, MouseMiddle = 0x04, Mouse4 = 0x05, Mouse5 = 0x06, Backspace = 0x08, Tab = 0x09, Enter = 0x0D, Shift = 0x10, Ctrl = 0x11, Alt = 0x12, Escape = 0x1B, Space = 0x20, CapsLock = 0x14, Pause = 0x13, NumpadEnter = 0x0E, PageUp = 0x21, PageDown = 0x22, End = 0x23, Home = 0x24, Left = 0x25, Up = 0x26, Right = 0x27, Down = 0x28, PrintScreen = 0x2C, Insert = 0x2D, Delete = 0x2E, LeftWin = 0x5B, RightWin, Menu, NumLock = 0x90, ScrollLock,
    N0 = '0', N1, N2, N3, N4, N5, N6, N7, N8, N9, A = 'A', B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z, F1 = 0x70, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12, F13, F14, F15, F16, F17, F18, F19, F20, F21, F22, F23, F24,
    Numpad0 = 0x60, Numpad1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8, Numpad9, NumpadMultiply, NumpadAdd, NumpadSeparator, NumpadSubtract, NumpadDecimal, NumpadDivide, LeftShift = 0xA0, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt,
    Semicolon = 0xBA, Equals, Comma, Minus, Period, Slash, Grave, LeftBracket = 0xDB, Backslash, RightBracket, Quote, Oem8, Oem102 = 0xE2 // the place of these on the keyboard depends on the language; Oem102 is the key next to the left Shift
};
enum class PadButton : u16 { Up = 1, Down = 2, Left = 4, Right = 8, Start = 16, Back = 32, LeftStick = 64, RightStick = 128, LeftShoulder = 256, RightShoulder = 512, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000 };
struct Gamepad { bool connected = false; float2 left, right; f32 leftTrigger = 0, rightTrigger = 0; u16 buttons = 0, previous = 0; };

// Input state of the game. In the editor it is only fed while the game view has the focus.
namespace input {
CORE_API bool down(Key k); CORE_API bool pressed(Key k); CORE_API bool released(Key k); CORE_API bool repeated(Key k); // pressed/released are true for one frame, even for a tap shorter than a frame; repeated also again and again while the key is held, as when typing
CORE_API const string& typed(); // what was written in this frame, UTF-8, in the language of the keyboard; see also ui::field
CORE_API Key key(string_view name); CORE_API string keyName(Key k); // "W", "Space", "Numpad5"; Key(0) when there is none
CORE_API float2 mouseDelta(); CORE_API float2 mousePosition(); CORE_API f32 wheel(); // delta in raw counts, position in view pixels
CORE_API const Gamepad& gamepad(); CORE_API bool down(PadButton b); CORE_API bool pressed(PadButton b);
CORE_API float2 moveAxis(); // WASD, arrows or left stick: x right, y forward, length <= 1. When there are actions called forward, back, left and right it uses those, so that the player can change them
// Actions: names with any number of keys, from "input" in project.json or bind(). A minus turns the direction around: "D Right -A -Left PadLX". Keys: every name of Key above (letters, digits, F1.., Space, Enter, Shift, LeftShift, Numpad5, Comma, ...), MouseLeft/Right/Middle, Mouse4/5, MouseX/Y, WheelUp/Down, PadA/B/X/Y, PadUp.., PadLB/RB/LT/RT, PadStart/Back, PadL3/R3, PadLX/LY/RX/RY
CORE_API void bind(string_view action, string_view keys); CORE_API string binding(string_view action); CORE_API void unbind(); CORE_API string listen(); // listen: the key that was pressed in this frame, for a menu that changes bindings with game::setOption("input", ...)
CORE_API bool down(string_view action); CORE_API bool pressed(string_view action); CORE_API bool released(string_view action); CORE_API f32 value(string_view action); // value: -1..1, mouse in counts
CORE_API void lockCursor(bool on); CORE_API bool cursorLocked();
CORE_API void rumble(f32 low, f32 high);
CORE_API void inject(Key k, bool isDown); CORE_API void injectMouse(float2 delta); CORE_API void injectText(string_view utf8); // automation
// engine side
CORE_API void newFrame(bool active, float2 viewOrigin, float2 viewSize); CORE_API void onKey(u32 vk, bool isDown); CORE_API void onChar(u32 utf16); CORE_API void onMouseRaw(f32 dx, f32 dy); CORE_API void onWheel(f32 d); CORE_API void onMouseMove(f32 x, f32 y); CORE_API void reset();
} // namespace input

struct WindowDesc { string title = "Core"; u32 width = 1600, height = 900; bool maximized = false, fullscreen = false, visible = true; };
class CORE_API Window : NoCopy {
public:
    explicit Window(const WindowDesc& d); ~Window();
    bool pump(); // processes messages; false when the window was closed
    void* handle() const { return m_hwnd; } u32 width() const { return m_w; } u32 height() const { return m_h; } bool minimized() const { return m_minimized; } bool focused() const; f32 dpiScale() const;
    void setTitle(string_view t); void setFullscreen(bool on); bool fullscreen() const { return m_fullscreen; } void close() { m_open = false; } void show(); void setSize(u32 w, u32 h); /* centred, of what is inside, at 100 % scaling */ void maximize(); bool maximized() const;
    std::function<bool(void* hwnd, u32 msg, u64 w, i64 l)> hook; // returns true when the message was consumed (UI)
    std::function<void(const vector<string>&)> onDrop; std::function<bool()> onClose; // onClose: return false to keep the window open
    i64 message(void* hwnd, u32 msg, u64 w, i64 l);
private:
    void* m_hwnd = nullptr; u32 m_w = 0, m_h = 0; bool m_open = true, m_minimized = false, m_fullscreen = false; i32 m_saved[5] = {};
};
CORE_API string openFileDialog(void* hwnd, const char* title, const vector<std::pair<string, string>>& filters = {}); CORE_API string openFolderDialog(void* hwnd, const char* title, string_view startIn = {});
CORE_API void whileWaiting(std::function<void()> f); // runs again and again while such a window is open, so that the program goes on drawing
CORE_API void openInShell(string_view path); // Explorer, default program
} // namespace core
