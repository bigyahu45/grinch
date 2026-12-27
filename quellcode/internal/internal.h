// GRINCH internal mode (Linux): shared state for the in-process native library.
#pragma once
#include <cstdint>
#include <string>

namespace grinch { class InternalGame; }

namespace grinch::internal {
extern bool g_ready;      // full init (jvm + mc + imgui + input hooks) done
extern void* g_window;    // the game's GLFWwindow*

// internal/glfw_input.cpp -- ImGui platform backend + GLFW callback chain
bool initInputPlatform(void* window); // ImGui IO + clipboard, no callbacks yet
bool installInput(void* window);      // hook the GLFW callbacks (only while in a world)
void uninstallInput(void* window);
void refreshInput(void* window);      // re-chains if the game replaced one of our callbacks
void inputNewFrame();                 // call before ImGui::NewFrame()

// internal/gl_hook.cpp
enum class PresentStatus : int { Failed = -1, Waiting = 0, Ready = 1 };
PresentStatus presentFrame();
InternalGame& gameAdapter();
bool acceptsInput();
void stopPresentation();

// internal/menu.cpp
namespace menu {
void applyTheme(float density); // framebuffer pixels per window pixel
void render();          // between ImGui::NewFrame and ImGui::Render
float backdropAlpha();  // blur/dim intensity for the current fade animation
#ifdef GRINCH_TRACE
void debugSelect(const std::string& id); // opens the menu with this module selected
float debugScroll(float y);              // scrolls the settings, returns how far they go
#endif
}
}
