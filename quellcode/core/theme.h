// GRINCH shared palette. All colors are 0xAARRGGBB everywhere in core;
// renderers convert to their native format (ImGui wants ABGR floats) via abgr().
#pragma once
#include <cstdint>

namespace grinch::theme {

constexpr uint32_t ACCENT_A = 0xFF6E8F4C;
constexpr uint32_t ACCENT_B = 0xFF9FC274;
constexpr uint32_t ACCENT   = ACCENT_B;

constexpr uint32_t INK    = 0xFF1B211F; // window
constexpr uint32_t RAIL   = 0xFF151A18; // navigation, HUD bars
constexpr uint32_t RAISED = 0xFF27302C; // selection, fields
constexpr uint32_t LINE   = 0xFF2C3531;
constexpr uint32_t CARD   = 0xEB1B211F; // HUD cards

constexpr uint32_t TEXT       = 0xFFE8EBE4;
constexpr uint32_t TEXT_DIM   = 0xFFA3ADA6;
constexpr uint32_t TEXT_FAINT = 0xFF7F8B84;

// Semantic.
constexpr uint32_t GREEN  = 0xFF55E07F;
constexpr uint32_t RED     = 0xFFFF5C5C;
constexpr uint32_t ORANGE  = 0xFFFFAA55;
constexpr uint32_t YELLOW  = 0xFFFFE066;
constexpr uint32_t WHITE   = 0xFFFFFFFF;
constexpr uint32_t BLACK   = 0xFF000000;

// 0xAARRGGBB -> 0xAABBGGRR (ImGui's native packing).
inline uint32_t abgr(uint32_t argb) {
  return (argb & 0xFF00FF00u) | ((argb & 0x00FF0000u) >> 16) | ((argb & 0x000000FFu) << 16);
}
inline float r(uint32_t argb) { return ((argb >> 16) & 0xFF) / 255.f; }
inline float g(uint32_t argb) { return ((argb >> 8) & 0xFF) / 255.f; }
inline float b(uint32_t argb) { return (argb & 0xFF) / 255.f; }
inline float a(uint32_t argb) { return ((argb >> 24) & 0xFF) / 255.f; }

// The GUI Theme color for a hue in degrees, 0xAARRGGBB. Saturation and value are the accent's own.
inline uint32_t hueColor(float hue, float val = 0.76f, uint32_t alpha = 0xFF) {
  const float sat = 0.40f;
  float h = hue / 60.f;
  while (h < 0.f) h += 6.f;
  while (h >= 6.f) h -= 6.f;
  int sector = (int)h;
  float f = h - sector, p = val * (1.f - sat), q = val * (1.f - sat * f), t = val * (1.f - sat * (1.f - f));
  float c[6][3] = { { val, t, p }, { q, val, p }, { p, val, t }, { p, q, val }, { t, p, val }, { val, p, q } };
  auto byte = [](float x) { return (uint32_t)(x * 255.f + 0.5f); };
  return (alpha << 24) | (byte(c[sector][0]) << 16) | (byte(c[sector][1]) << 8) | byte(c[sector][2]);
}
static constexpr float kDefaultHue = 87.f; // ACCENT

// 0..1 mix of ACCENT_A and ACCENT_B.
constexpr uint32_t accentMix(float t) {
  uint32_t out = 0xFF000000u;
  for (int shift = 0; shift <= 16; shift += 8) {
    float a = (float)((ACCENT_A >> shift) & 0xFF), b = (float)((ACCENT_B >> shift) & 0xFF);
    out |= (uint32_t)(a + (b - a) * t) << shift;
  }
  return out;
}

} // namespace grinch::theme
