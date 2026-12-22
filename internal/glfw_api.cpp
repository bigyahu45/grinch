#include "internal/glfw_api.h"

namespace grinch::glfw {

Api api;

bool bind(const int64_t* a, int count) {
  if (!a || count < RequiredCount) return false;
  for (int i = 0; i < RequiredCount; i++)
    if (!a[i]) return false;
  auto at = [&](int i) -> void* { return i < count ? reinterpret_cast<void*>(static_cast<intptr_t>(a[i])) : nullptr; };
  Api next;
  next.getCurrentContext = reinterpret_cast<decltype(next.getCurrentContext)>(at(GetCurrentContext));
  next.getWindowSize = reinterpret_cast<decltype(next.getWindowSize)>(at(GetWindowSize));
  next.getFramebufferSize = reinterpret_cast<decltype(next.getFramebufferSize)>(at(GetFramebufferSize));
  next.getCursorPos = reinterpret_cast<decltype(next.getCursorPos)>(at(GetCursorPos));
  next.setKeyCallback = reinterpret_cast<decltype(next.setKeyCallback)>(at(SetKeyCallback));
  next.setCharCallback = reinterpret_cast<decltype(next.setCharCallback)>(at(SetCharCallback));
  next.setMouseButtonCallback = reinterpret_cast<decltype(next.setMouseButtonCallback)>(at(SetMouseButtonCallback));
  next.setScrollCallback = reinterpret_cast<decltype(next.setScrollCallback)>(at(SetScrollCallback));
  next.setCursorPosCallback = reinterpret_cast<decltype(next.setCursorPosCallback)>(at(SetCursorPosCallback));
  next.getProcAddress = reinterpret_cast<decltype(next.getProcAddress)>(at(GetProcAddress));
  next.getClipboardString = reinterpret_cast<decltype(next.getClipboardString)>(at(GetClipboardString));
  next.setClipboardString = reinterpret_cast<decltype(next.setClipboardString)>(at(SetClipboardString));
  api = next;
  return true;
}

} // namespace grinch::glfw
