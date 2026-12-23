// GRINCH shared palette. All colors are 0xAARRGGBB everywhere in core;
// renderers convert to their native format (ImGui wants ABGR floats) via abgr().
#pragma once
#include <cstdint>

namespace grinch::theme {

constexpr uint32_t ACCENT = 0xFF9FC274; // the default only: draw with accent()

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

// Hue in degrees, the rest 0..1. hueColor: the accent color for a hue.
inline uint32_t hsv(float hue, float sat, float val, uint32_t alpha = 0xFF) {
  float h = hue / 60.f;
  while (h < 0.f) h += 6.f;
  while (h >= 6.f) h -= 6.f;
  int sector = (int)h;
  float f = h - sector, p = val * (1.f - sat), q = val * (1.f - sat * f), t = val * (1.f - sat * (1.f - f));
  float c[6][3] = { { val, t, p }, { q, val, p }, { p, val, t }, { p, q, val }, { t, p, val }, { val, p, q } };
  auto byte = [](float x) { return (uint32_t)(x * 255.f + 0.5f); };
  return (alpha << 24) | (byte(c[sector][0]) << 16) | (byte(c[sector][1]) << 8) | byte(c[sector][2]);
}
inline uint32_t hueColor(float hue, float val = 0.76f, uint32_t alpha = 0xFF) { return hsv(hue, 0.40f, val, alpha); }
static constexpr float kDefaultHue = 87.f; // ACCENT

// ---- the color picked in the settings, set once per frame on the render thread
inline float liveHue = kDefaultHue;
inline void setHue(float hue) { liveHue = hue; }
inline uint32_t accent() { return hueColor(liveHue); }
// darker (0) to full (1) accent
inline uint32_t accentMix(float t) { return hueColor(liveHue, 0.56f + 0.20f * t); }
// A surface color in the tone of the picked accent; brightness and saturation stay.
inline uint32_t tint(uint32_t base) {
  if (liveHue == kDefaultHue) return base;
  const float cr = r(base), cg = g(base), cb = b(base);
  const float hi = cr > cg ? (cr > cb ? cr : cb) : (cg > cb ? cg : cb);
  const float lo = cr < cg ? (cr < cb ? cr : cb) : (cg < cb ? cg : cb);
  return hsv(liveHue, hi > 0.f ? (hi - lo) / hi : 0.f, hi, base >> 24);
}

} // namespace grinch::theme
