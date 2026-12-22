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

namespace grinch::internal {

namespace {

using namespace grinch::glfw;

glfw::KeyFun g_prevKey = nullptr;
glfw::CharFun g_prevChar = nullptr;
glfw::MouseButtonFun g_prevMouse = nullptr;
glfw::ScrollFun g_prevScroll = nullptr;
glfw::CursorPosFun g_prevCursor = nullptr;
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
  if (key == client().menuKey && action == PRESS) dlogf("input: menu key pressed (accepts=%d open=%d)", (int)acceptsInput(), (int)client().menuOpen.load());
  if (acceptsInput()) {
    const bool down = action == PRESS || action == REPEAT;
    // track key state for modules + menu/hotkeys (fresh presses only reach Client)
    if (key > 0) client().handleKey(key, down, !client().menuOpen.load());
    if (client().menuOpen.load()) {
      // menu open == typing into ImGui (it's modal over the one game window)
      ImGuiIO& io = ImGui::GetIO();
      feedMods(io, mods);
      ImGuiKey ik = toImGuiKey(key);
      if (ik != ImGuiKey_None) io.AddKeyEvent(ik, down);
      return; // swallowed
    }
  }
  if (g_prevKey) g_prevKey(w, key, scancode, action, mods);
}

void onChar(Window* w, unsigned int codepoint) {
  if (acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddInputCharacter(codepoint);
    return;
  }
  if (g_prevChar) g_prevChar(w, codepoint);
}

void onMouseButton(Window* w, int button, int action, int mods) {
  if (acceptsInput()) {
    const bool down = action == PRESS;
    if (button >= 0 && button < 3) {
      if (down) {
        if (!client().handleMouseButton(button, true)) return; // a behavior swallowed the click
      } else {
        client().handleMouseButton(button, false);
      }
    }
    if (client().menuOpen.load()) {
      ImGuiIO& io = ImGui::GetIO();
      feedMods(io, mods);
      feedMousePos(io, w);
      if (button >= 0 && button < ImGuiMouseButton_COUNT) io.AddMouseButtonEvent(button, down);
      return; // swallowed
    }
  }
  if (g_prevMouse) g_prevMouse(w, button, action, mods);
}

void onScroll(Window* w, double dx, double dy) {
  if (acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddMouseWheelEvent((float)dx, (float)dy);
    return;
  }
  if (g_prevScroll) g_prevScroll(w, dx, dy);
}

void onCursorPos(Window* w, double x, double y) {
  if (acceptsInput() && client().menuOpen.load()) {
    ImGui::GetIO().AddMousePosEvent((float)x, (float)y);
    return;
  }
  if (g_prevCursor) g_prevCursor(w, x, y);
}

// Install `ours` and remember whatever was there before, unless that already is ours.
template <typename Fun, typename Setter>
void chain(Setter set, Window* w, Fun ours, Fun& prev) {
  Fun old = set(w, ours);
  if (old != ours) prev = old;
}

template <typename Fun, typename Setter>
void unchain(Setter set, Window* w, Fun ours, Fun& prev) {
  Fun current = set(w, prev);          // put the game's callback back ...
  if (current != ours) set(w, current); // ... unless somebody else replaced ours meanwhile
  prev = nullptr;
}

} // namespace

bool installInput(void* window) {
  if (!window || !api.setKeyCallback) return false;
  chain(api.setKeyCallback, window, onKey, g_prevKey);
  chain(api.setCharCallback, window, onChar, g_prevChar);
  chain(api.setMouseButtonCallback, window, onMouseButton, g_prevMouse);
  chain(api.setScrollCallback, window, onScroll, g_prevScroll);
  chain(api.setCursorPosCallback, window, onCursorPos, g_prevCursor);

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

void uninstallInput(void* window) {
  if (!window || !api.setKeyCallback) return;
  unchain(api.setKeyCallback, window, onKey, g_prevKey);
  unchain(api.setCharCallback, window, onChar, g_prevChar);
  unchain(api.setMouseButtonCallback, window, onMouseButton, g_prevMouse);
  unchain(api.setScrollCallback, window, onScroll, g_prevScroll);
  unchain(api.setCursorPosCallback, window, onCursorPos, g_prevCursor);
}

void refreshInput(void* window) {
  if (!window) return;
  chain(api.setKeyCallback, window, onKey, g_prevKey);
  chain(api.setCharCallback, window, onChar, g_prevChar);
  chain(api.setMouseButtonCallback, window, onMouseButton, g_prevMouse);
  chain(api.setScrollCallback, window, onScroll, g_prevScroll);
  chain(api.setCursorPosCallback, window, onCursorPos, g_prevCursor);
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
