// Auto Drain against a small fake world: whose liquid it collects, and that it only aims at
// source blocks a bucket would really pick up.
#include "core/client.h"
#include "core/behaviors.h"
#include "modules/own_liquids.h"
#include <array>
#include <cstdio>
#include <map>
#include <thread>

using namespace grinch;
namespace liq = grinch::bh::liquids;
using Pos = std::array<int, 3>;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

struct Cell { std::string name; bool source; };

class World final : public Game {
public:
  std::map<Pos, Cell> blocks;
  std::vector<Pos> scooped;
  uint64_t epoch = 1;
  float yaw = 0, pitch = 0;
  Vec3 eye;
  static Pos at(const Vec3& p) { return { (int)std::floor(p.x), (int)std::floor(p.y), (int)std::floor(p.z) }; }

  std::string blockNameAt(const Vec3& p) override { auto i = blocks.find(at(p)); return i == blocks.end() ? "" : i->second.name; }
  int liquidSourceAt(const Vec3& p) override { auto i = blocks.find(at(p)); return i != blocks.end() && i->second.source; }
  uint64_t activityWorld() override { return epoch; }
  void setRotation(float y, float p, bool) override { yaw = y; pitch = p; }
  void useItem() override { // an empty bucket: first source on the look ray, other blocks stop it
    Vec3 d = mcLookDir(yaw, pitch);
    for (float t = 0; t < 5.f; t += 0.01f) {
      auto i = blocks.find(at(eye + d * t));
      if (i == blocks.end()) continue;
      if (i->second.source) { scooped.push_back(i->first); blocks.erase(i); return; }
      if (i->second.name != "water" && i->second.name != "lava") return;
    }
  }
  void attack(uint64_t) override {}
  void leftClick() override {}
  void swapAttack(uint64_t, int, bool) override {}
  void useItemOn(Vec3, Vec3, int) override {}
  void setKey(int, bool) override {}
  void jump() override {}
  void setSprint(bool) override {}
  void dropHeld(bool) override {}
  void clickSlot(int, int, const char*) override {}
  int slot = -1; // last hotbar switch
  void setHotbar(int s) override { slot = s; }
  void closeScreen() override {}
  void setTimer(float) override {}
  void sendChat(const std::string&) override {}
  bool blockAt(const Vec3& p) override { auto n = blockNameAt(p); return !n.empty() && n != "water" && n != "lava"; }
  void holdFakeLag(bool) override {}
  void executeOnGameThread(std::function<void()> fn) override { fn(); }
};

static World* w;
static GameSnapshot s;
static Module* m;

static void set(const char* id, int v) { m->find(id)->i = v; }
static void put(int x, int y, int z, const char* n, bool src = true) { w->blocks[{ x, y, z }] = { n, src }; }
static void mine(int x, int y, int z, const char* n) { put(x, y, z, n); liq::placed(x, y, z); }
static void check() { std::this_thread::sleep_for(std::chrono::milliseconds(55)); m->behavior->frame(*m, *w, s); }
static std::vector<Pos> run(int ticks = 6) {
  w->scooped.clear();
  for (int i = 0; i < ticks; i++) { check(); m->behavior->tick(*m, *w, s); }
  return w->scooped;
}
static void reset() { w->blocks.clear(); liq::clear(); }

int main() {
  World world;
  w = &world;
  client().init(w);
  m = client().mm().byId("auto-drain");
  s.inGame = true;
  s.self.pos = Vec3(0.5f, 64.f, 0.5f);
  s.self.eye = world.eye = Vec3(0.5f, 65.62f, 0.5f);
  s.self.heldName = "bucket";
  m->enabled = true;
  m->find("auto-drain-delay-min")->f = m->find("auto-drain-delay-max")->f = 0;
  m->find("auto-drain-swap-back")->b = false;
  m->find("auto-drain-own-delay")->f = 0;
  enum { Ignore, Only, All };
  CHECK(m->ival("auto-drain-own") == Ignore); // recognised without changing a setting

  for (int mode : { 0, 1 }) { // Legit, Silent Aim
    set("auto-drain-mode", mode);
    s.self.yaw = world.yaw = 0; s.self.pitch = world.pitch = 38; // Legit looks at (0, 64, 2)
    for (const char* kind : { "water", "lava" }) {
      reset(); set("auto-drain-own", Ignore);
      mine(0, 64, 2, kind);
      CHECK(run().empty());
      set("auto-drain-own", Only);
      CHECK((run() == std::vector<Pos>{ { 0, 64, 2 } }));
      reset(); put(0, 64, 2, kind); // somebody else's
      CHECK(run().empty());
      set("auto-drain-own", Ignore);
      CHECK((run() == std::vector<Pos>{ { 0, 64, 2 } }));
      reset(); mine(0, 64, 2, kind); set("auto-drain-own", All);
      CHECK((run() == std::vector<Pos>{ { 0, 64, 2 } }));
    }
  }

  // Silent Aim: enemy water behind and beside ours. Ours stays, the reachable one goes.
  reset(); set("auto-drain-own", Ignore);
  mine(1, 64, 0, "water"); put(2, 64, 0, "water", false); put(1, 64, 1, "water", false);
  put(-2, 64, 0, "water");
  CHECK((run() == std::vector<Pos>{ { -2, 64, 0 } }));
  CHECK(world.blocks.count({ 1, 64, 0 }));
  // our source stands in the way: leave it rather than scoop ours
  reset(); mine(0, 65, 1, "water"); mine(0, 64, 1, "water"); put(0, 64, 3, "water");
  CHECK(run().empty());
  // standing in our own water, enemy lava next to us
  reset(); mine(0, 65, 0, "water"); put(2, 64, 0, "lava");
  CHECK(run().empty());
  // only the stream of a source out of reach: nothing to scoop
  reset(); put(1, 64, 0, "water", false);
  CHECK(run().empty());

  // a source that formed between two of ours is ours
  reset(); mine(1, 64, 0, "water"); mine(1, 64, 2, "water"); put(1, 64, 1, "water");
  CHECK(run().empty());

  // ours was removed, then an enemy pours at the same place: not ours any more
  reset(); mine(-1, 64, 0, "water"); check();
  world.blocks.clear(); check();
  put(-1, 64, 0, "water");
  CHECK((run() == std::vector<Pos>{ { -1, 64, 0 } }));

  // a refused placement never becomes ours; another dimension starts empty
  reset(); liq::placed(-1, 64, 0); check(); put(-1, 64, 0, "water");
  CHECK(run().size() == 1);
  reset(); mine(-1, 64, 0, "water"); check(); world.epoch++; check();
  CHECK(run().size() == 1);

  // Only Mine waits for its delay
  reset(); set("auto-drain-own", Only); m->find("auto-drain-own-delay")->f = 400;
  mine(-1, 64, 0, "water");
  CHECK(run(3).empty());
  CHECK(run(8).size() == 1);

  // tracked while the module is off
  reset(); set("auto-drain-own", Ignore); m->enabled = false;
  mine(-1, 64, 0, "water"); check(); m->enabled = true;
  CHECK(run().empty());

  // Swap Normal takes an empty bucket, never a full one
  reset(); m->find("auto-drain-swap")->i = 1;
  s.self.heldName = "diamond_sword";
  s.self.hotbar[1].itemName = "minecraft:water_bucket"; s.self.hotbar[1].empty = false;
  put(-1, 64, 0, "water"); world.slot = -1;
  run();
  CHECK(world.slot == -1);
  s.self.hotbar[2].itemName = "minecraft:bucket"; s.self.hotbar[2].empty = false;
  run();
  CHECK(world.slot == 2);

  if (failures) return 1;
  std::puts("Auto Drain checks passed");
  return 0;
}
