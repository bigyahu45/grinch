// GRINCH shared palette. All colors are 0xAARRGGBB everywhere in core;
// renderers convert to their native format (ImGui wants ABGR floats) via abgr().
#pragma once
#include <cmath>
#include <cstdint>

namespace grinch::theme {

constexpr uint32_t ACCENT = 0xFFAFE6C1; // the default only: draw with accent()
constexpr uint32_t ON_ACCENT = 0xFF141414; // text on a pastel

// Surfaces: only their brightness against INK counts, tint() puts them on the picked client color.
constexpr uint32_t INK    = 0xFF1B211F; // window
constexpr uint32_t RAIL   = 0xFF151A18; // navigation, HUD bars
constexpr uint32_t RAISED = 0xFF27302C; // selection, fields
constexpr uint32_t LINE   = 0xFF2C3531;
constexpr uint32_t CARD   = 0xEB1B211F; // HUD cards

// Straight on the game. On a surface use text(), textDim(), textFaint().
constexpr uint32_t TEXT       = 0xFFE8EBE4;
constexpr uint32_t TEXT_DIM   = 0xFFA3ADA6;
constexpr uint32_t TEXT_FAINT = 0xFF7F8B84;

// Semantic.
constexpr uint32_t GREEN  = 0xFFA6F2BC;
constexpr uint32_t BLUE   = 0xFFA6CBFF;
constexpr uint32_t RED     = 0xFFFFA6A6;
constexpr uint32_t ORANGE  = 0xFFFFCFA6;
constexpr uint32_t YELLOW  = 0xFFFFF0A6;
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
inline constexpr float kSoft = 0.24f, kBright = 0.90f; // saturation and brightness of the accent
inline uint32_t hueColor(float hue, float val = kBright, uint32_t alpha = 0xFF) { return hsv(hue, kSoft, val, alpha); }
static constexpr float kDefaultHue = 140.f; // ACCENT

// Any color as a pastel: hue and alpha stay, strong colors get pale and light. Greys, black and white stay.
inline constexpr float kPastel = 0.35f; // most saturation there is
inline uint32_t pastel(uint32_t c) {
  const float cr = r(c), cg = g(c), cb = b(c);
  const float hi = cr > cg ? (cr > cb ? cr : cb) : (cg > cb ? cg : cb);
  const float lo = cr < cg ? (cr < cb ? cr : cb) : (cg < cb ? cg : cb);
  const float d = hi - lo, sat = hi > 0.f ? d / hi : 0.f;
  if (sat <= kPastel + 0.01f || hi < 0.06f) return c; // rounding: a pastel stays exactly as it is
  const float h = hi == cr ? (cg - cb) / d : hi == cg ? 2.f + (cb - cr) / d : 4.f + (cr - cg) / d;
  float k = (sat - kPastel) / 0.25f;
  if (k > 1.f) k = 1.f;
  return hsv(h * 60.f, kPastel, hi < 0.9f ? hi + (0.9f - hi) * k : hi, c >> 24);
}
inline uint32_t mix(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int s = 0; s < 32; s += 8) {
    const float x = (float)((a >> s) & 0xFF), y = (float)((b >> s) & 0xFF);
    out |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
  }
  return out;
}

// ---- the colors picked in the settings, set once per frame on the render thread
inline float liveHue = kDefaultHue;
inline void setHue(float hue) { liveHue = hue; }
static constexpr float kDefaultTone = 7.f; // 0 black .. 100 white
inline float liveTone = kDefaultTone;
static constexpr float kNoColor = -20.f; // below 0: plain greys
inline float liveClientHue = kNoColor;   // the color of the surfaces, apart from the accent
inline void setClientHue(float hue) { liveClientHue = hue; }
inline void setTone(float tone) { liveTone = tone < 0.f ? 0.f : tone > 100.f ? 100.f : tone; }

inline uint32_t accent() { return hueColor(liveHue); }
// darker (0) to full (1) accent
inline uint32_t accentMix(float t) { return hueColor(liveHue, kBright - 0.20f * (1.f - t)); }

inline uint32_t grey(float v) {
  const uint32_t b = (uint32_t)((v < 0.f ? 0.f : v > 255.f ? 255.f : v) + 0.5f);
  return 0xFF000000u | b << 16 | b << 8 | b;
}
// Black over a pastel to white, as bright as grey(v): text reads the same on every hue.
inline uint32_t surface(float v, float hue) {
  if (hue < 0.f) return grey(v);
  v = v < 0.f ? 0.f : v > 255.f ? 255.f : v;
  const uint32_t c = hsv(hue, kPastel, 1.f);
  auto linear = [](float x) { return std::pow(x, 2.2f); };
  const float bright = 255.f * std::pow(0.2126f * linear(r(c)) + 0.7152f * linear(g(c)) + 0.0722f * linear(b(c)), 1.f / 2.2f);
  return v <= bright ? mix(BLACK, c, v / bright) : mix(c, WHITE, (v - bright) / (255.f - bright));
}
inline uint32_t surface(float v) { return surface(v, liveClientHue); }
inline constexpr float kFlip = 118.f; // white and black text are equally readable on this grey
inline float toneByte() { return liveTone * 2.55f; }
inline bool light() { return toneByte() >= kFlip; }
// 1 on the grey where text is hardest to read, 0 at black and white
inline float middle() { const float d = toneByte() - kFlip; return 1.f - (d < 0.f ? -d / kFlip : d / (255.f - kFlip)); }
// A surface on the picked black to white: the same steps between surfaces, turned around on a light one.
inline uint32_t tint(uint32_t base) {
  const float step = (g(base) - g(INK)) * 255.f * (1.f - 0.7f * middle());
  return (surface(toneByte() + (light() ? -step : step)) & 0x00FFFFFFu) | (base & 0xFF000000u);
}
inline uint32_t text() { return light() ? grey(20.f * (1.f - middle())) : grey(236.f + 19.f * middle()); }
inline uint32_t textDim() { return mix(surface(toneByte()), text(), 0.70f + 0.25f * middle()); }
inline uint32_t textFaint() { return mix(surface(toneByte()), text(), 0.50f + 0.35f * middle()); }
inline uint32_t accentText() { return light() ? text() : accent(); } // a pastel cannot be read on white
inline uint32_t wash(uint32_t alpha) { return (text() & 0x00FFFFFFu) | alpha << 24; }

} // namespace grinch::theme
