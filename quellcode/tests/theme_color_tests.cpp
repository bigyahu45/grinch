// Every module draws with the picked accent, and the ESP color settings reach the screen.
#include "core/client.h"
#include "core/behaviors.h"
#include "modules/helpers.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

using namespace grinch;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

class NoGame final : public Game {
  void attack(uint64_t) override {} void leftClick() override {} void swapAttack(uint64_t, int, bool) override {}
  void useItem() override {} void useItemOn(Vec3, Vec3, int) override {} void setRotation(float, float, bool) override {}
  void setKey(int, bool) override {} void jump() override {} void setSprint(bool) override {} void dropHeld(bool) override {}
  void clickSlot(int, int, const char*) override {} void setHotbar(int) override {} void closeScreen() override {}
  void setTimer(float) override {} void sendChat(const std::string&) override {}
  bool blockAt(const Vec3& p) override { return p.y < 63.f; } void holdFakeLag(bool) override {}
  void executeOnGameThread(std::function<void()> fn) override { fn(); }
};

static std::set<uint32_t> seen; // rgb only
static void see(uint32_t c) { if (c >> 24) seen.insert(c & 0xFFFFFF); }
static bool has(uint32_t c) { return seen.count(c & 0xFFFFFF) > 0; }

int main() {
  NoGame game;
  client().init(&game);
  DrawList dl;
  dl.line = [](Vec2, Vec2, uint32_t c, float) { see(c); };
  dl.triangleFilled = [](Vec2, Vec2, Vec2, uint32_t c) { see(c); };
  dl.rectFilled = [](Vec2, Vec2, uint32_t c, float) { see(c); };
  dl.rectOutline = [](Vec2, Vec2, uint32_t c, float, float) { see(c); };
  dl.circle = [](Vec2, float, uint32_t c, int, float) { see(c); };
  dl.circleFilled = [](Vec2, float, uint32_t c, uint32_t o, int) { see(c); see(o); };
  dl.text = [](Vec2, const std::string&, uint32_t c, float) { see(c); };
  dl.textSize = [](const std::string& t, float size) { return Vec2(t.size() * size * 0.5f, size); };
  dl.bezier = [](Vec2, Vec2, Vec2, uint32_t c, float) { see(c); };

  GameSnapshot s;
  s.inGame = true;
  s.self.pos = Vec3(0.5f, 64, 0.5f); s.self.eye = s.cameraEye = Vec3(0.5f, 65.62f, 0.5f);
  s.self.heldName = "bow"; s.self.id = 1;
  EntityInfo e;
  e.kind = EntKind::Player; e.name = "Enemy"; e.typeName = "minecraft:player"; e.handle = 7; e.id = 7;
  e.pos = e.prevPos = Vec3(0.5f, 64, 6.5f); e.health = 10; e.distance = 6; e.uuidVersion = 4; e.inTab = true;
  s.entities.push_back(e);
  EntityInfo it = e;
  it.kind = EntKind::Item; it.name = "Diamond"; it.typeName = "minecraft:item"; it.itemId = "minecraft:diamond"; it.handle = 8; it.id = 8; it.pos = it.prevPos = Vec3(1.5f, 64, 5.5f);
  s.entities.push_back(it); s.items.push_back(it);

  auto draw = [&](Module& m) {
    seen.clear();
    client().applyThemeColor();
    for (int i = 0; i < 5; i++) { s.time = nowMs(); m.behavior->frame(m, game, s); m.behavior->draw2D(m, s, dl); }
  };

  auto& mm = client().mm();
  Setting* hue = mm.byId("options")->find("options-gui-hue");
  hue->f = 8;
  client().applyThemeColor();
  const uint32_t red = theme::accent();
  CHECK((red & 0xFFFFFF) != (theme::ACCENT & 0xFFFFFF));
  Setting* tone = mm.byId("options")->find("options-gui-tone");

  // readable on every step from black to white
  auto contrast = [](uint32_t a, uint32_t b) {
    auto lum = [](uint32_t c) {
      auto f = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
      return 0.2126f * f(theme::r(c)) + 0.7152f * f(theme::g(c)) + 0.0722f * f(theme::b(c)) + 0.05f;
    };
    const float x = lum(a), y = lum(b);
    return x > y ? x / y : y / x;
  };
  Setting* base = mm.byId("options")->find("options-gui-client-hue");
  for (int h = -20; h <= 360; h += h < 0 ? 20 : 15)
  for (int t = 0; t <= 100; t++) {
    base->f = (float)h;
    tone->f = (float)t;
    client().applyThemeColor();
    const uint32_t bg = theme::tint(theme::INK);
    const float a = contrast(theme::text(), bg), b = contrast(theme::textDim(), bg), c = contrast(theme::textFaint(), bg);
    if (a < 4.5f || b < 3.9f || c < 3.f) { std::printf("FAIL hue %d tone %d: contrast %.1f %.1f %.1f\n", h, t, a, b, c); ++failures; }
    if (h < 0) CHECK(theme::r(bg) == theme::g(bg) && theme::g(bg) == theme::b(bg)); // plain grey until a color is picked
    else if (t >= 7 && t < 95) { // a pastel, seen as a color from the default darkness on
      const float hi = std::max({ theme::r(bg), theme::g(bg), theme::b(bg) }), lo = std::min({ theme::r(bg), theme::g(bg), theme::b(bg) });
      CHECK(hi > lo && (hi - lo) / hi <= theme::kPastel + 0.05f);
    }
    CHECK(theme::accent() == red); // the accent is a color of its own
  }
  tone->f = 100.f;
  client().applyThemeColor();
  CHECK(theme::tint(theme::INK) == 0xFFFFFFFF && theme::text() == 0xFF141414);
  tone->f = theme::kDefaultTone;
  base->f = theme::kNoColor;
  client().applyThemeColor();

  // whatever goes in, only pastels, greys, black and white come out, and a second time changes nothing
  for (int h = 0; h < 360; h += 7)
    for (float sat = 0.f; sat <= 1.f; sat += 0.1f)
      for (float val = 0.f; val <= 1.f; val += 0.1f) {
        const uint32_t in = theme::hsv((float)h, sat, val, 0x80), out = theme::pastel(in);
        const float hi = std::max({ theme::r(out), theme::g(out), theme::b(out) }), lo = std::min({ theme::r(out), theme::g(out), theme::b(out) });
        if ((hi >= 0.06f && (hi - lo) / hi > theme::kPastel + 0.02f) || theme::pastel(out) != out || out >> 24 != 0x80) { std::printf("FAIL pastel %08X -> %08X\n", in, out); ++failures; }
      }
  for (int h = 0; h < 360; h++) CHECK(theme::pastel(theme::hueColor((float)h)) == theme::hueColor((float)h));

  int accented = 0;
  for (auto& m : mm.modules) {
    if (!m->behavior) continue;
    m->enabled = true;
    draw(*m);
    for (uint32_t stale : { theme::ACCENT, theme::hueColor(theme::kDefaultHue), 0xFF6E8F4Cu, 0xFF9510ACu, 0xFFC131DAu, theme::INK })
      if (has(stale)) { std::printf("FAIL %s still draws %06X\n", m->id.c_str(), stale & 0xFFFFFF); ++failures; }
    accented += has(red);
    m->enabled = false;
  }
  std::printf("%d modules drew the picked accent\n", accented);
  CHECK(accented >= 5);

  Module& esp = *mm.byId("player-esp");
  esp.enabled = true;
  esp.find("player-esp-health-bar")->b = true;
  esp.find("player-esp-health-low")->color = 0xFFD2E1FF; esp.find("player-esp-health-high")->color = 0xFFD2E1FF;
  draw(esp);
  CHECK(has(red) && has(0xD2E1FF));
  s.entities[0].teamColor = 0xFF123456;
  draw(esp);
  CHECK(has(0x123456));                                  // team color by default
  esp.find("player-esp-menu-color")->b = false;
  esp.find("player-esp-color")->color = 0xFFABCDEF;
  esp.find("player-esp-features-gradient")->b = false;
  for (int mode = 0; mode < 4; mode++) {
    esp.find("player-esp-box-mode")->i = mode;
    draw(esp);
    CHECK(has(0xABCDEF) && !has(0x123456));              // the custom one wins
  }
  esp.find("player-esp-features-gradient")->b = true;
  for (int mode = 0; mode < 2; mode++) {
    esp.find("player-esp-box-mode")->i = mode;
    draw(esp);
    CHECK(seen.size() > 6);                              // bands between the two colors
  }
  s.entities[0].friend_ = true;
  esp.find("player-esp-friend-color")->color = 0xFF445566;
  s.entities.pop_back();                                 // the item keeps the custom color
  draw(esp);
  CHECK(!has(0xABCDEF) && has(0x445566));
  s.entities.push_back(it);

  Module& items = *mm.byId("item-esp");
  items.enabled = true;
  items.find("item-esp-background-color")->color = 0xFF070809;
  draw(items);
  CHECK(has(0x070809) && has(red));

  if (failures) return 1;
  std::puts("Theme color checks passed");
  return 0;
}
