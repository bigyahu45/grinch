#pragma once
#include "imgui.h"

namespace grinch::theme {

enum class FontWeight { Regular, Semibold, Bold };

ImFont* loadFont(FontWeight weight, float size, float density = 1.f);

} // namespace grinch::theme
