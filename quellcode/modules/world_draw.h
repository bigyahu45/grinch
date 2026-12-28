// Drawing on the ground and in the world, shared by the activity and finder modules.
#pragma once
#include "core/activity_data.h"
#include "core/branding.h"
#include "modules/helpers.h"

namespace grinch::worlddraw {
namespace a = activity;
using bh::hudbox::place;
using bh::w2s;

inline float number(Module& m, const char* id, float fallback, float low, float high) {
  auto* value = m.find(id);
  return value && std::isfinite(value->f) ? std::clamp(value->f, low, high) : fallback;
}
inline uint32_t opacity(uint32_t c, unsigned alpha) { return (c & 0x00ffffffu) | (std::min(alpha, 255u) << 24); }
inline uint32_t accent(Module& m, const char* theme, const char* color) {
  return m.bval(theme) ? theme::hueColor(bh::guiHue()) : opacity(m.cval(color), 255);
}
inline Vec3 vec(a::Position p) { return {float(p.x), float(p.y), float(p.z)}; }
inline a::Position pos(Vec3 p) { return {p.x, p.y, p.z}; }
inline std::string coordinates(a::Position p) { char text[96]; snprintf(text, sizeof(text), "X %.0f  Z %.0f", p.x, p.z); return text; }
inline void notify(Game& game, const std::string& text, uint32_t color, bool chat, bool popup, bool sound) {
  bool written = chat && game.localMessage(std::string("[") + branding::name + "] " + text);
  if (popup || (chat && !written)) client().notify(text, color, 5.f);
  if (sound) systemBeep();
}
inline Vec2 card(Module& m, const GameSnapshot& s, DrawList& dl, uint32_t color,
  const std::string& title, float width, float height, float defaultY, float defaultX = 16) {
  Vec2 p = place(m, s, width, height, defaultX, defaultY);
  dl.rectFilled(p, p + Vec2(width, height), opacity(theme::tint(theme::INK), 235), 0);
  dl.rectOutline(p, p + Vec2(width, height), opacity(color, 100), 1, 0);
  dl.rectFilled(p + Vec2(9, 11), p + Vec2(12, 27), color, 0);
  dl.text(p + Vec2(20, 10), title, theme::text(), 14);
  return p;
}
inline void label(DrawList& dl, Vec2 at, const std::string& text, uint32_t color, float size = 12) {
  Vec2 extent = dl.textSize(text, size);
  Vec2 p(at.x - extent.x * .5f, at.y - extent.y - 5);
  dl.rectFilled(p - Vec2(5, 3), p + extent + Vec2(5, 3), opacity(theme::tint(theme::INK), 220), 0);
  dl.text(p, text, color, size);
}
inline void worldLine(DrawList& dl, const GameSnapshot& s, a::Position from, a::Position to, uint32_t color, float width = 1) {
  Vec2 p, q;
  if (w2s(s, vec(from), p) && w2s(s, vec(to), q) && std::isfinite(p.x) && std::isfinite(q.x) && std::isfinite(p.y) && std::isfinite(q.y) && std::abs(p.x) < 100000 && std::abs(q.x) < 100000 && std::abs(p.y) < 100000 && std::abs(q.y) < 100000)
    dl.line(p, q, color, width);
}
inline void tile(DrawList& dl, const GameSnapshot& s, a::Chunk c, double height, uint32_t color, bool box, bool bright) {
  if (!a::validChunk(c)) return;
  a::Position corners[4] = {{c.x * 16.0, height, c.z * 16.0}, {c.x * 16.0, height, c.z * 16.0 + 16},
    {c.x * 16.0 + 16, height, c.z * 16.0 + 16}, {c.x * 16.0 + 16, height, c.z * 16.0}};
  Vec2 p[4]; bool projected = true;
  for (int i = 0; i < 4; ++i) projected &= w2s(s, vec(corners[i]), p[i]) && std::isfinite(p[i].x) && std::isfinite(p[i].y) && std::abs(p[i].x) < 100000 && std::abs(p[i].y) < 100000;
  if (projected && dl.triangleFilled) {
    dl.triangleFilled(p[0], p[1], p[2], opacity(color, bright ? 75 : 22));
    dl.triangleFilled(p[0], p[2], p[3], opacity(color, bright ? 75 : 22));
  }
  for (int i = 0; i < 4; ++i) {
    worldLine(dl, s, corners[i], corners[(i + 1) % 4], opacity(color, bright ? 240 : 105), bright ? 1.7f : 1.f);
    if (box) {
      auto upper = corners[i]; upper.y += 16;
      auto next = corners[(i + 1) % 4]; next.y += 16;
      worldLine(dl, s, corners[i], upper, opacity(color, 110));
      worldLine(dl, s, upper, next, opacity(color, 130));
    }
  }
}
inline void circle(DrawList& dl, const GameSnapshot& s, a::Position center, double radius, uint32_t color) {
  a::Position old{center.x + radius, center.y, center.z};
  for (int i = 1; i <= 64; ++i) {
    double angle = i * 6.283185307179586 / 64;
    a::Position next{center.x + std::cos(angle) * radius, center.y, center.z + std::sin(angle) * radius};
    worldLine(dl, s, old, next, color); old = next;
  }
}
} // namespace grinch::worlddraw
