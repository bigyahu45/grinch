// GRINCH Linux: GLFW entry points of the *game's own* GLFW library.
//
// Minecraft talks to GLFW through LWJGL, which loads libglfw privately (RTLD_LOCAL), so this
// library must not link against or dlsym() "libglfw.so" itself: that would be a second,
// uninitialised GLFW. Instead the Java side hands over the addresses that LWJGL resolved
// (org.lwjgl.glfw.GLFW.Functions.*), in the order of enum Fn below.
#pragma once
#include <cstdint>

namespace grinch::glfw {

using Window = void;
using GlProc = void (*)();
using KeyFun = void (*)(Window*, int key, int scancode, int action, int mods);
using CharFun = void (*)(Window*, unsigned int codepoint);
using MouseButtonFun = void (*)(Window*, int button, int action, int mods);
using ScrollFun = void (*)(Window*, double xoffset, double yoffset);
using CursorPosFun = void (*)(Window*, double x, double y);

#undef MOD_SHIFT // windows.h has macros of these names
#undef MOD_CONTROL
#undef MOD_ALT
constexpr int PRESS = 1, REPEAT = 2;
constexpr int MOD_SHIFT = 1, MOD_CONTROL = 2, MOD_ALT = 4, MOD_SUPER = 8;

// Keep in sync with GrinchClient.GLFW_FUNCTIONS (Java).
enum Fn : int {
  GetCurrentContext, GetWindowSize, GetFramebufferSize, GetCursorPos,
  SetKeyCallback, SetCharCallback, SetMouseButtonCallback, SetScrollCallback, SetCursorPosCallback,
  GetProcAddress,
  // optional
  GetClipboardString, SetClipboardString,
  FnCount,
  RequiredCount = GetClipboardString
};

struct Api {
  Window* (*getCurrentContext)() = nullptr;
  void (*getWindowSize)(Window*, int*, int*) = nullptr;
  void (*getFramebufferSize)(Window*, int*, int*) = nullptr;
  void (*getCursorPos)(Window*, double*, double*) = nullptr;
  KeyFun (*setKeyCallback)(Window*, KeyFun) = nullptr;
  CharFun (*setCharCallback)(Window*, CharFun) = nullptr;
  MouseButtonFun (*setMouseButtonCallback)(Window*, MouseButtonFun) = nullptr;
  ScrollFun (*setScrollCallback)(Window*, ScrollFun) = nullptr;
  CursorPosFun (*setCursorPosCallback)(Window*, CursorPosFun) = nullptr;
  GlProc (*getProcAddress)(const char*) = nullptr;
  const char* (*getClipboardString)(Window*) = nullptr;
  void (*setClipboardString)(Window*, const char*) = nullptr;
};

extern Api api;

// Bind the table from the addresses passed by Java. Returns false if a required one is 0.
bool bind(const int64_t* addresses, int count);

} // namespace grinch::glfw
