// GRINCH key codes: GLFW codes are shared by the menu, behaviors, and Minecraft key mappings.
// The Linux input hook receives GLFW key codes directly from the game window.
#pragma once
#include <string>

namespace grinch::keys {

// GLFW 3.x subset (do not renumber -- Minecraft's KeyMapping tables use these too).
// Mouse buttons occupy the otherwise-unused 8..15 range (GLFW button + 8) so behaviors can hold
// the use/attack KeyMappings through the same setKey() path.
enum : int {
  K_MOUSE_LEFT = 8, K_MOUSE_RIGHT = 9, K_MOUSE_MIDDLE = 10,
  K_MOUSE_4 = 11, K_MOUSE_5, K_MOUSE_6, K_MOUSE_7, K_MOUSE_8, // the side buttons: tracked and bound like keys
  K_SPACE = 32, K_APOSTROPHE = 39, K_COMMA = 44, K_MINUS = 45, K_PERIOD = 46, K_SLASH = 47,
  K_0 = 48, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,
  K_SEMICOLON = 59, K_EQUAL = 61,
  K_A = 65, K_B, K_C, K_D, K_E, K_F, K_G, K_H, K_I, K_J, K_K, K_L, K_M,
  K_N, K_O, K_P, K_Q, K_R, K_S, K_T, K_U, K_V, K_W, K_X, K_Y, K_Z,
  K_LEFT_BRACKET = 91, K_BACKSLASH = 92, K_RIGHT_BRACKET = 93, K_GRAVE = 96,
  K_ESCAPE = 256, K_ENTER = 257, K_TAB = 258, K_BACKSPACE = 259, K_INSERT = 260, K_DELETE = 261,
  K_RIGHT = 262, K_LEFT = 263, K_DOWN = 264, K_UP = 265, K_PAGE_UP = 266, K_PAGE_DOWN = 267,
  K_HOME = 268, K_END = 269, K_CAPS_LOCK = 280, K_SCROLL_LOCK = 281, K_NUM_LOCK = 282,
  K_PRINT_SCREEN = 283, K_PAUSE = 284,
  K_F1 = 290, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12,
  K_KP_0 = 320, K_KP_1, K_KP_2, K_KP_3, K_KP_4, K_KP_5, K_KP_6, K_KP_7, K_KP_8, K_KP_9,
  K_KP_DECIMAL = 330, K_KP_DIVIDE = 331, K_KP_MULTIPLY = 332, K_KP_SUBTRACT = 333,
  K_KP_ADD = 334, K_KP_ENTER = 335, K_KP_EQUAL = 336,
  K_LEFT_SHIFT = 340, K_LEFT_CONTROL = 341, K_LEFT_ALT = 342, K_LEFT_SUPER = 343,
  K_RIGHT_SHIFT = 344, K_RIGHT_CONTROL = 345, K_RIGHT_ALT = 346, K_RIGHT_SUPER = 347,
  K_MENU = 348
};

inline bool isMouse(int key) { return key >= K_MOUSE_LEFT && key <= K_MOUSE_8; }

// Human name for display in the menu ("R-Shift", "F3", "G", "Left click"...).
inline std::string name(int glfwKey) {
  if (!glfwKey) return "None";
  if (glfwKey >= K_A && glfwKey <= K_Z) return std::string(1, (char)glfwKey);
  if (glfwKey >= K_0 && glfwKey <= K_9) return std::string(1, (char)glfwKey);
  if (glfwKey >= K_F1 && glfwKey <= K_F12) return "F" + std::to_string(glfwKey - K_F1 + 1);
  if (glfwKey >= K_MOUSE_4 && glfwKey <= K_MOUSE_8) return "Mouse " + std::to_string(glfwKey - K_MOUSE_LEFT + 1);
  switch (glfwKey) {
    case K_MOUSE_LEFT: return "Left click"; case K_MOUSE_RIGHT: return "Right click"; case K_MOUSE_MIDDLE: return "Middle click";
    case K_SPACE: return "Space"; case K_ENTER: return "Enter"; case K_KP_ENTER: return "Num-Enter";
    case K_TAB: return "Tab"; case K_BACKSPACE: return "Backspace"; case K_ESCAPE: return "Esc";
    case K_INSERT: return "Insert"; case K_DELETE: return "Delete";
    case K_RIGHT: return "Right"; case K_LEFT: return "Left"; case K_DOWN: return "Down"; case K_UP: return "Up";
    case K_PAGE_UP: return "PgUp"; case K_PAGE_DOWN: return "PgDn"; case K_HOME: return "Home"; case K_END: return "End";
    case K_LEFT_SHIFT: return "L-Shift"; case K_RIGHT_SHIFT: return "R-Shift";
    case K_LEFT_CONTROL: return "L-Ctrl"; case K_RIGHT_CONTROL: return "R-Ctrl";
    case K_LEFT_ALT: return "L-Alt"; case K_RIGHT_ALT: return "R-Alt";
    case K_CAPS_LOCK: return "Caps"; case K_NUM_LOCK: return "NumLock";
    case K_GRAVE: return "`"; case K_MINUS: return "-"; case K_EQUAL: return "=";
    case K_LEFT_BRACKET: return "["; case K_RIGHT_BRACKET: return "]";
    case K_SEMICOLON: return ";"; case K_APOSTROPHE: return "'";
    case K_COMMA: return ","; case K_PERIOD: return "."; case K_SLASH: return "/";
    case K_BACKSLASH: return "\\";
  }
  if (glfwKey >= K_KP_0 && glfwKey <= K_KP_9) return "Num" + std::to_string(glfwKey - K_KP_0);
  return "Key" + std::to_string(glfwKey);
}

} // namespace grinch::keys
