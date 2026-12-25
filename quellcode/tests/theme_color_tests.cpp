// Every module draws with the picked accent, and the ESP color settings reach the screen.
#include "core/client.h"
#include "core/behaviors.h"
#include "modules/helpers.h"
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
  CHECK(theme::tint(theme::INK) != theme::INK);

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
  esp.find("player-esp-health-low")->color = 0xFF010203; esp.find("player-esp-health-high")->color = 0xFF010203;
  draw(esp);
  CHECK(has(red) && has(0x010203));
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
  draw(esp);
  CHECK(!has(0xABCDEF));

  Module& items = *mm.byId("item-esp");
  items.enabled = true;
  items.find("item-esp-background-color")->color = 0xFF070809;
  draw(items);
  CHECK(has(0x070809) && has(red));

  if (failures) return 1;
  std::puts("Theme color checks passed");
  return 0;
}
