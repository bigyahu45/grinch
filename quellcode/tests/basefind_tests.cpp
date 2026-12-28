// Finder modules: what a chunk gives away, and how Base Chance ranks places.
#include "modules/basefind_math.h"
#include <cstdio>

using namespace grinch::finder;

struct World { // four sections of stone from y 0
  ChunkBlocks c;
  World() {
    c.chunk = {2, -3}; c.table = {{"stone", "", 0}, {"air", "", 0}, {"cave_air", "", 0}};
    for (int i = 0; i < 4; ++i) { SectionBlocks s; s.y = i; s.blocks = s.lightValid = true; c.sections.push_back(s); }
  }
  uint16_t id(const BlockInfo& b) {
    for (size_t i = 0; i < c.table.size(); ++i) if (c.table[i].name == b.name && c.table[i].props == b.props) return uint16_t(i);
    c.table.push_back(b); return uint16_t(c.table.size() - 1);
  }
  void set(int x, int y, int z, const std::string& n, const std::string& props = "", int light = 0) { c.sections[size_t(y >> 4)].cells[size_t((y & 15) * 256 + z * 16 + x)] = id({n, props, uint8_t(light)}); }
  void lit(int x, int y, int z, int v) { auto& b = c.sections[size_t(y >> 4)].light[size_t(((y & 15) * 256 + z * 16 + x) >> 1)]; b = x & 1 ? uint8_t((b & 15) | v << 4) : uint8_t((b & 240) | v); }
  void glow(int x, int y, int z, int v) { for (int a = 0; a < 16; ++a) for (int b = 0; b < 64; ++b) for (int d = 0; d < 16; ++d) lit(a, b, d, std::max(0, v - std::abs(a - x) - std::abs(b - y) - std::abs(d - z))); }
  Facts run(Dim d = Dim::Overworld, bool outsideAir = false) { return analyze(c, d, {}, [=](int, int, int) { return outsideAir; }); }
};

int main() {
  int bad = 0;
  auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); bad++; } };
  { World w; Facts f = w.run(); check(baseScore(f, false) == 0 && f.holes.empty() && f.tunnels.empty() && f.stairs.empty() && f.traces.empty() && f.hiddenLight.empty(), "plain stone gives nothing"); }
  { World w; w.set(4, 20, 4, "purple_shulker_box"); w.set(5, 20, 4, "hopper"); w.set(6, 20, 4, "crafting_table"); Facts f = w.run();
    check(baseScore(f, false) >= 11, "shulker, hopper and crafting table score high"); check(storageCount(f) == 2, "two storage blocks"); check(f.storageAt.x >= 36 && f.storageAt.z == -44, "position in world coordinates"); }
  { World w; for (const char* n : {"chest", "furnace", "white_bed", "torch", "oak_door", "bell", "farmland"}) w.set(int(w.c.table.size()), 20, 4, n); Facts f = w.run(); check(f.village && baseScore(f, false) == 0, "a village is not a base"); }
  { World w; w.set(1, 5, 1, "deepslate", "Block{minecraft:deepslate}[axis=y]"); check(w.run().strong.empty(), "upright deepslate is natural"); w.set(2, 5, 1, "deepslate", "Block{minecraft:deepslate}[axis=x]"); check(w.run().strong.count("turned deepslate") == 1, "turned deepslate was placed"); }
  { World w; for (int y = 10; y < 22; ++y) w.set(5, y, 5, "air"); w.set(1, 1, 1, "hopper"); check(baseScore(w.run(), false, true) == 0, "a hopper next to trial chambers says nothing"); Facts f = w.run(); check(f.holes.size() == 1 && f.holes[0].a.y == 10 && f.holes[0].b.y == 21, "a 1x1 shaft across a section border"); }
  { World w; for (int y = 10; y < 22; ++y) w.set(0, y, 5, "air"); check(w.run().holes.size() == 1, "a shaft at the chunk border"); check(w.run(Dim::Overworld, true).holes.empty(), "no shaft when the neighbour is open"); }
  { World w; for (int y = 10; y < 22; ++y) for (int x = 5; x < 8; ++x) w.set(x, y, 5, "air"); check(w.run().holes.empty(), "a wide pit is no shaft"); }
  { World w; for (int x = 2; x < 13; ++x) for (int y = 30; y < 32; ++y) w.set(x, y, 7, "cave_air"); Facts f = w.run(); check(f.tunnels.size() == 1 && f.holes.empty(), "a 1x2 tunnel"); }
  { World w; for (int z = 0; z < 16; ++z) for (int y = 15; y < 17; ++y) w.set(9, y, z, "air"); check(w.run().tunnels.size() == 1, "a tunnel along z across a section border"); }
  { World w; for (int x = 2; x < 13; ++x) for (int y = 30; y < 33; ++y) w.set(x, y, 7, "air"); check(w.run().tunnels.empty(), "three high is a cave"); }
  { World w; for (int i = 0; i < 9; ++i) for (int h = 0; h < 3; ++h) w.set(3 + i, 12 + i + h, 6, "air"); Facts f = w.run(); check(f.stairs.size() == 1, "a dug staircase"); }
  { World w; for (int x = 3; x < 8; ++x) for (int y = 3; y < 8; ++y) for (int z = 3; z < 8; ++z) w.set(x, y, z, "cave_air"); check(w.run().traces.empty(), "an untouched cave"); w.set(5, 5, 5, "air"); check(w.run().traces.size() == 1, "one removed block in a cave"); }
  { World w; auto frame = [&](int x) { for (int y = 10; y < 15; ++y) for (int i = 0; i < 4; ++i) if (i == 0 || i == 3 || y == 10 || y == 14) w.set(x + i, y, 4, "obsidian"); };
    frame(3); check(w.run().portals.size() == 1, "an unlit portal frame"); w.set(12, 12, 12, "crying_obsidian"); check(w.run().portals.empty(), "a ruined portal is natural"); w.set(4, 11, 4, "nether_portal"); check(w.run().portals.size() == 1, "a lit portal counts anyway"); }
  { World w; for (int i = 0; i < 6; ++i) w.set(i, 30, 3, "kelp", i < 3 ? "[age=25]" : "[age=21]"); Facts f = w.run(); check(f.kelp == 6 && f.kelpGrown == 3, "half of the kelp has grown"); }
  { World w; w.glow(7, 20, 7, 14); check(w.run().hiddenLight.size() == 1, "light without a lamp"); w.set(7, 20, 7, "torch", "", 14); check(w.run().hiddenLight.empty(), "a torch explains its light"); }
  { World w; w.c.spawners = {{1, 2, 3, 20}, {4, 5, 6, 311}}; Facts f = w.run(); check(f.spawners.size() == 1 && f.spawners[0].x == 4, "only the used spawner"); }
  { World w; w.c.sections[0].fresh = 1; w.c.sections[1].fresh = -1; check(w.run().fresh > 0, "a new chunk"); w.c.sections[0].fresh = 0; check(w.run().fresh < 0, "an old chunk"); }

  check(baseChance(20, 1, 1, 20, 0) > .88f && baseChance(20, 1, 1, 20, 0) < .92f, "90 % at the full time");
  check(baseChance(5, 1, 1, 20, 0) < baseChance(10, 1, 1, 20, 0), "longer is likelier");
  check(baseChance(5, 4, 1, 20, 0) > baseChance(5, 1, 1, 20, 0), "coming back is likelier");
  check(baseChance(20, 1, 12, 20, 0) < .3f, "a crowd is a spawn, not a base");
  check(baseChance(5, 1, 1, 20, 1) > baseChance(5, 1, 1, 20, 0), "blocks raise the chance");
  StayMap m;
  int64_t t = 1000;
  for (int i = 0; i < 600; ++i) m.see("Bob", {10 + i / 30 % 2, 5}, 30, 1, t++); // paces over a chunk border
  for (int i = 0; i < 8; ++i) m.see("Eve", {40 + i, 5}, 70, 1, t++);           // runs past
  auto s = m.spots(20, 1, {});
  check(s.size() == 1 && s[0].player == "Bob" && s[0].visits == 1 && s[0].seconds > 590 && s[0].y == 30, "one place, one visit, whole time");
  t += 1000; for (int i = 0; i < 60; ++i) m.see("Bob", {10, 5}, 30, 1, t++);
  check(m.spots(20, 1, {})[0].visits == 2, "a second visit after a break");
  StayMap r; check(r.load(m.save()) && r.spots(20, 1, {}).size() == 1 && std::abs(r.spots(20, 1, {})[0].chance - m.spots(20, 1, {})[0].chance) < .01f, "survives a restart");
  check(!r.load("{broken") && !r.load("{}") && r.load("[[1,2],[1,2,3,4,5,6,7],null]") && r.empty(), "a damaged file is harmless");
  m.see("", {0, 0}, 0, 1, t); m.see("X", {0, 0}, 0, -1, t); check(m.spots(20, 0, {}).size() <= 2, "nonsense is ignored");
  if (!bad) std::puts("base finding ok");
  return bad;
}
