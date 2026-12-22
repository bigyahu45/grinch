#include "core/theme_ui.h"
#include "vendor/schibsted-grotesk/font_data.h"

namespace grinch::theme {

ImFont* loadFont(FontWeight weight, float size, float density) {
  static const ImWchar ranges[] = { 0x0020, 0x024F, 0x2013, 0x2014, 0x2018, 0x201E, 0x2026, 0x2026, 0 };
  const unsigned int* data = kSchibstedRegular;
  unsigned int bytes = kSchibstedRegularSize;
  if (weight == FontWeight::Semibold) { data = kSchibstedSemibold; bytes = kSchibstedSemiboldSize; }
  if (weight == FontWeight::Bold) { data = kSchibstedBold; bytes = kSchibstedBoldSize; }
  ImFontConfig cfg;
  cfg.FontDataOwnedByAtlas = false;
  cfg.OversampleH = 3;
  cfg.OversampleV = 1;
  cfg.PixelSnapH = density == 1.f;
  cfg.RasterizerDensity = density;
  return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned int*>(data), (int)bytes, size, &cfg, ranges);
}

} // namespace grinch::theme
