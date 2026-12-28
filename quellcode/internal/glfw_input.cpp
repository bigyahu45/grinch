// GRINCH Linux input: chains the game's GLFW callbacks and acts as the ImGui platform backend.
//   menu closed -> every event flows to the game untouched; we only track key/mouse state.
//   menu open   -> events feed ImGui and are swallowed (the game never sees them).
// This is the GLFW equivalent of the former Win32 WndProc subclass. GLFW calls the callbacks on the
// thread that pumps events (Minecraft's render thread), the same thread that presents frames.
#include "internal/internal.h"
#include "internal/glfw_api.h"
#include "core/client.h"
#include "core/keys.h"
#include "core/util.h"
#include "imgui.h"
#include <algorithm>
#include <iterator>
#include <vector>

namespace grinch::internal {

namespace {

using namespace grinch::glfw;

// Everything that was installed below us, oldest first. Another mod may wrap *our* callback and
// call it as its "previous" one. Once we are in front of that mod again, simply calling it would
// come straight back to us, forever. Nested calls therefore go one entry further down.
template <typename Fun>
struct Slot {
  std::vector<Fun> below;
  int depth = 0;
  bool topRestored = false; // uninstalled: GLFW calls below.back() itself

  bool nested() const { return depth > 0; }

  template <typename... Args>
  void forward(Args... args) {
    const int index = (int)below.size() - 1 - depth - (topRestored && below.size() > 1 ? 1 : 0);
    if (index < 0) return;
    Fun next = below[(size_t)index];
    ++depth;
    next(args...);
    --depth;
  }
};

Slot<glfw::KeyFun> g_key;
Slot<glfw::CharFun> g_char;
Slot<glfw::MouseButtonFun> g_mouse;
Slot<glfw::ScrollFun> g_scroll;
Slot<glfw::CursorPosFun> g_cursor;
bool g_installed = false;

// Whoever got the press of a key or button also gets its repeats and its release. Otherwise a key
// that opens or closes the menu stays "down" forever for one side: Esc would only work every
// second time, and the player would keep walking behind the open menu.
bool g_menuKey[512] = {};
bool g_menuButton[8] = {};
double g_lastFrameSec = 0.0;

ImGuiKey toImGuiKey(int k) {
  using namespace grinch::keys;
  if (k >= K_0 && k <= K_9) return (ImGuiKey)(ImGuiKey_0 + (k - K_0));
  if (k >= K_A && k <= K_Z) return (ImGuiKey)(ImGuiKey_A + (k - K_A));
  if (k >= K_F1 && k <= K_F12) return (ImGuiKey)(ImGuiKey_F1 + (k - K_F1));
  if (k >= K_KP_0 && k <= K_KP_9) return (ImGuiKey)(ImGuiKey_Keypad0 + (k - K_KP_0));
  switch (k) {
    case K_APOSTROPHE: return ImGuiKey_Apostrophe;
    case K_COMMA: return ImGuiKey_Comma;
    case K_MINUS: return ImGuiKey_Minus;
    case K_PERIOD: return ImGuiKey_Period;
    case K_SLASH: return ImGuiKey_Slash;
    case K_SEMICOLON: return ImGuiKey_Semicolon;
    case K_EQUAL: return ImGuiKey_Equal;
    case K_LEFT_BRACKET: return ImGuiKey_LeftBracket;
    case K_BACKSLASH: return ImGuiKey_Backslash;
    case K_RIGHT_BRACKET: return ImGuiKey_RightBracket;
    case K_GRAVE: return ImGuiKey_GraveAccent;
    case K_SPACE: return ImGuiKey_Space;
    case K_ESCAPE: return ImGuiKey_Escape;
    case K_ENTER: return ImGuiKey_Enter;
    case K_TAB: return ImGuiKey_Tab;
    case K_BACKSPACE: return ImGuiKey_Backspace;
    case K_INSERT: return ImGuiKey_Insert;
    case K_DELETE: return ImGuiKey_Delete;
    case K_RIGHT: return ImGuiKey_RightArrow;
    case K_LEFT: return ImGuiKey_LeftArrow;
    case K_DOWN: return ImGuiKey_DownArrow;
    case K_UP: return ImGuiKey_UpArrow;
    case K_PAGE_UP: return ImGuiKey_PageUp;
    case K_PAGE_DOWN: return ImGuiKey_PageDown;
    case K_HOME: return ImGuiKey_Home;
    case K_END: return ImGuiKey_End;
    case K_CAPS_LOCK: return ImGuiKey_CapsLock;
    case K_SCROLL_LOCK: return ImGuiKey_ScrollLock;
    case K_NUM_LOCK: return ImGuiKey_NumLock;
    case K_PRINT_SCREEN: return ImGuiKey_PrintScreen;
    case K_PAUSE: return ImGuiKey_Pause;
    case K_KP_DECIMAL: return ImGuiKey_KeypadDecimal;
    case K_KP_DIVIDE: return ImGuiKey_KeypadDivide;
    case K_KP_MULTIPLY: return ImGuiKey_KeypadMultiply;
    case K_KP_SUBTRACT: return ImGuiKey_KeypadSubtract;
    case K_KP_ADD: return ImGuiKey_KeypadAdd;
    case K_KP_ENTER: return ImGuiKey_KeypadEnter;
    case K_KP_EQUAL: return ImGuiKey_KeypadEqual;
    case K_LEFT_SHIFT: return ImGuiKey_LeftShift;
    case K_LEFT_CONTROL: return ImGuiKey_LeftCtrl;
    case K_LEFT_ALT: return ImGuiKey_LeftAlt;
    case K_LEFT_SUPER: return ImGuiKey_LeftSuper;
    case K_RIGHT_SHIFT: return ImGuiKey_RightShift;
    case K_RIGHT_CONTROL: return ImGuiKey_RightCtrl;
    case K_RIGHT_ALT: return ImGuiKey_RightAlt;
    case K_RIGHT_SUPER: return ImGuiKey_RightSuper;
    case K_MENU: return ImGuiKey_Menu;
    default: return ImGuiKey_None;
  }
}

// On X11 the modifier flags of an event describe the state *before* it, so the key itself decides.
int fixMods(int key, bool down, int mods) {
  using namespace grinch::keys;
  int bit = 0;
  if (key == K_LEFT_SHIFT || key == K_RIGHT_SHIFT) bit = MOD_SHIFT;
  if (key == K_LEFT_CONTROL || key == K_RIGHT_CONTROL) bit = MOD_CONTROL;
  if (key == K_LEFT_ALT || key == K_RIGHT_ALT) bit = MOD_ALT;
  if (key == K_LEFT_SUPER || key == K_RIGHT_SUPER) bit = MOD_SUPER;
  return down ? mods | bit : mods & ~bit;
}

void feedMods(ImGuiIO& io, int mods) {
  io.AddKeyEvent(ImGuiMod_Ctrl, (mods & MOD_CONTROL) != 0);
  io.AddKeyEvent(ImGuiMod_Shift, (mods & MOD_SHIFT) != 0);
  io.AddKeyEvent(ImGuiMod_Alt, (mods & MOD_ALT) != 0);
  io.AddKeyEvent(ImGuiMod_Super, (mods & MOD_SUPER) != 0);
}

void feedMousePos(ImGuiIO& io, Window* w) {
  double x = 0, y = 0;
  api.getCursorPos(w, &x, &y);
  io.AddMousePosEvent((float)x, (float)y);
}

void onKey(Window* w, int key, int scancode, int action, int mods) {
  static int seen = 0;
  if (seen < 3) { ++seen; dlogf("input: key callback #%d key=%d action=%d accepts=%d", seen, key, action, (int)acceptsInput()); }
  if (key == client().menuKey && action == PRESS) dlogf("input: menu key %s pressed (accepts=%d open=%d)%s", keys::name(key).c_str(), (int)acceptsInput(),
    (int)client().menuOpen.load(), client().screenOpen.load() && !client().menuOpen.load() ? ", ignored: a game screen is open" : "");
  if (g_installed && !g_key.nested() && acceptsInput()) {
    const bool down = action == PRESS || action == REPEAT;
    // track key state for modules + menu/hotkeys (fresh presses only reach Client)
    const bool wasOpen = client().menuOpen.load();
    if (key > 0) client().handleKey(key, down, !wasOpen);
    const bool known = key >= 0 && key < 512;
    bool toMenu = wasOpen || client().menuOpen.load();
    if (known && action == PRESS) g_menuKey[key] = toMenu;
    else if (known) toMenu = g_menuKey[key];
    if (known && !down) g_menuKey[key] = false;
    if (toMenu) {
      // menu open == typing into ImGui (it's modal over the one game window)
      ImGuiIO& io = ImGui::GetIO();
      feedMods(io, fixMods(key, down, mods));
      ImGuiKey ik = toImGuiKey(key);
      if (ik != ImGuiKey_None) io.AddKeyEvent(ik, down);
      // Closing the menu makes the game read which keys are held (KeyMapping.setAll). It needs the
      // release of those too, or the player keeps walking.
      if (down || wasOpen || key == client().menuKey || key == keys::K_ESCAPE) return; // swallowed
    }
  }
  g_key.forward(w, key, scancode, action, mods);
}

void onChar(Window* w, unsigned int codepoint) {
  if (g_installed && !g_char.nested() && acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddInputCharacter(codepoint);
    return;
  }
  g_char.forward(w, codepoint);
}

void onMouseButton(Window* w, int button, int action, int mods) {
  if (g_installed && !g_mouse.nested() && acceptsInput()) {
    const bool down = action == PRESS;
    if (button >= 0 && button < 3) {
      if (down) {
        if (!client().handleMouseButton(button, true)) return; // a behavior swallowed the click
      } else {
        client().handleMouseButton(button, false);
      }
    }
    const bool known = button >= 0 && button < 8, wasOpen = client().menuOpen.load();
    // a side button is a key like any other: starts macros, toggles modules, can be picked in the menu
    if (known && button >= 3) client().handleKey(keys::K_MOUSE_LEFT + button, down, !wasOpen);
    bool toMenu = wasOpen || client().menuOpen.load();
    if (known && down) g_menuButton[button] = toMenu;
    else if (known) { toMenu = g_menuButton[button]; g_menuButton[button] = false; }
    if (toMenu) {
      ImGuiIO& io = ImGui::GetIO();
      feedMods(io, mods);
      feedMousePos(io, w);
      if (button >= 0 && button < ImGuiMouseButton_COUNT) io.AddMouseButtonEvent(button, down);
      return; // swallowed
    }
  }
  g_mouse.forward(w, button, action, mods);
}

void onScroll(Window* w, double dx, double dy) {
  if (g_installed && !g_scroll.nested() && acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddMouseWheelEvent((float)dx, (float)dy);
    return;
  }
  g_scroll.forward(w, dx, dy);
}

void onCursorPos(Window* w, double x, double y) {
  if (g_installed && !g_cursor.nested() && acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddMousePosEvent((float)x, (float)y);
    return;
  }
  g_cursor.forward(w, x, y);
}

// Install `ours` in front and remember what was there before, unless that already is ours.
template <typename Fun, typename Setter>
void chain(Setter set, Window* w, Fun ours, Slot<Fun>& slot) {
  Fun old = set(w, ours);
  slot.topRestored = false;
  if (!old || old == ours) return;
  auto& below = slot.below;
  below.erase(std::remove(below.begin(), below.end(), old), below.end());
  below.push_back(old);
}

template <typename Fun, typename Setter>
void unchain(Setter set, Window* w, Fun ours, Slot<Fun>& slot) {
  Fun current = set(w, slot.below.empty() ? nullptr : slot.below.back());
  if (current == ours) slot.topRestored = true;
  else set(w, current); // somebody else is in front of us: leave them there
}

// A key event from a macro: straight to the game and the mods below us, never back into Grinch.
void sendGameKey(int key, bool down) {
  if (!g_installed || !g_window) return;
  int mods = 0;
  auto held = [&](int k) { return client().keyDown(k) || (k == key && down); };
  if (held(keys::K_LEFT_SHIFT) || held(keys::K_RIGHT_SHIFT)) mods |= MOD_SHIFT;
  if (held(keys::K_LEFT_CONTROL) || held(keys::K_RIGHT_CONTROL)) mods |= MOD_CONTROL;
  if (held(keys::K_LEFT_ALT) || held(keys::K_RIGHT_ALT)) mods |= MOD_ALT;
  if (keys::isMouse(key)) g_mouse.forward(g_window, key - keys::K_MOUSE_LEFT, down ? PRESS : 0, mods);
  else g_key.forward(g_window, key, 0, down ? PRESS : 0, mods);
}

} // namespace

bool initInputPlatform(void* window) {
  if (!window || !api.setKeyCallback) return false;
  ImGuiIO& io = ImGui::GetIO();
  io.BackendPlatformName = "grinch_glfw_lwjgl";
  io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
  if (api.getClipboardString && api.setClipboardString) {
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    pio.Platform_GetClipboardTextFn = [](ImGuiContext*) -> const char* {
      return api.getClipboardString(g_window);
    };
    pio.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
      api.setClipboardString(g_window, text);
    };
  }
  io.AddFocusEvent(true);
  g_lastFrameSec = 0.0;
  return true;
}

bool installInput(void* window) {
  if (!window || !api.setKeyCallback) return false;
  if (!g_installed) {
    const std::string key = keys::name(client().menuKey);
    dlogf("input: world joined, input hooked, menu key is %s (%d)", key.c_str(), client().menuKey);
    static bool told = false; // once per session
    if (!told) client().notify("Grinch menu: press " + key, theme::accent(), 6.f);
    told = true;
  }
  g_installed = true;
  client().sendKey = sendGameKey;
  refreshInput(window);
  return true;
}

void uninstallInput(void* window) {
  if (!g_installed || !window || !api.setKeyCallback) return;
  client().macros.frame(nowMs(), true, client().snap().self, [](int) { return false; }, sendGameKey); // lets go of everything
  g_installed = false;
  dlogf("input: world left, input released");
  client().setMenuOpen(false);
  // no release events will arrive any more: nothing may stay "held"
  std::fill(std::begin(g_menuKey), std::end(g_menuKey), false);
  std::fill(std::begin(g_menuButton), std::end(g_menuButton), false);
  ImGui::GetIO().ClearInputKeys();
  ImGui::GetIO().ClearInputMouse();
  for (int k = 1; k < 512; k++)
    if (client().keyDown(k)) client().handleKey(k, false, false);
  for (int b = 0; b < 3; b++)
    if (client().mouseDown(b)) client().handleMouseButton(b, false);
  unchain(api.setKeyCallback, window, onKey, g_key);
  unchain(api.setCharCallback, window, onChar, g_char);
  unchain(api.setMouseButtonCallback, window, onMouseButton, g_mouse);
  unchain(api.setScrollCallback, window, onScroll, g_scroll);
  unchain(api.setCursorPosCallback, window, onCursorPos, g_cursor);
}

void refreshInput(void* window) {
  if (!window) return;
  chain(api.setKeyCallback, window, onKey, g_key);
  chain(api.setCharCallback, window, onChar, g_char);
  chain(api.setMouseButtonCallback, window, onMouseButton, g_mouse);
  chain(api.setScrollCallback, window, onScroll, g_scroll);
  chain(api.setCursorPosCallback, window, onCursorPos, g_cursor);
}

void inputNewFrame() {
  ImGuiIO& io = ImGui::GetIO();
  int w = 0, h = 0, fw = 0, fh = 0;
  api.getWindowSize(g_window, &w, &h);
  api.getFramebufferSize(g_window, &fw, &fh);
  io.DisplaySize = ImVec2((float)w, (float)h);
  if (w > 0 && h > 0) io.DisplayFramebufferScale = ImVec2((float)fw / w, (float)fh / h);

  const double now = (double)nowUs() / 1e6;
  io.DeltaTime = g_lastFrameSec > 0.0 ? (float)std::max(1e-5, now - g_lastFrameSec) : 1.0f / 60.0f;
  g_lastFrameSec = now;

  if (client().menuOpen.load()) feedMousePos(io, g_window);
}

} // namespace grinch::internal
