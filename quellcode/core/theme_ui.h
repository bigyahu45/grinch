// ImGui look & feel shared by the in-game menu and the loader: dark glass,
// purple accent, rounded everything. Pure presentation -- no client state.
#pragma once
#include "imgui.h"

namespace grinch::theme {

struct Fonts {
  ImFont* main = nullptr;
  ImFont* bold = nullptr;
  ImFont* small = nullptr;
};

enum class FontWeight { Regular, Semibold, Bold };

// Load an installed Linux system font (Inter, Noto Sans, DejaVu Sans, Liberation Sans, ...)
// for the given weight. Returns nullptr when no suitable font file is installed.
ImFont* loadSystemFont(FontWeight weight, float size, const ImFontConfig* config = nullptr);

// Apply the shared style and the best installed UI font after CreateContext.
Fonts applyImGui();

} // namespace grinch::theme
