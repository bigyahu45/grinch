// The player's own macros: order, delays, conditions, screens, and that no key is left down.
#include "core/client.h"
#include "core/keys.h"
#include <cstdio>
#include <set>

using namespace grinch;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

struct Event { uint64_t at; int key; bool down; };
static std::vector<Event> events;
static std::set<int> fingers;
static uint64_t now = 1000;
static PlayerInfo self;
static void run(Macros& m, int ms, bool blocked = false) {
  for (uint64_t end = now + (uint64_t)ms; now < end; now += 5)
    m.frame(now, blocked, self, [](int k) { return fingers.count(k) > 0; }, [](int k, bool d) { events.push_back({ now, k, d }); });
}
static bool allUp() {
  std::set<int> down;
  for (auto& e : events) if (e.down) down.insert(e.key); else down.erase(e.key);
  return down.empty();
}
static void put(int slot, const char* item) { self.hotbar[slot].itemName = item; self.hotbar[slot].empty = !*item; self.hotbar[slot].count = 1; }

int main() {
  for (int i = 0; i < 9; i++) put(i, "");
  Macros m;
  Macro& a = m.add();
  const int id = a.id;
  a.key = keys::K_G;
  a.delayMin = 100; a.delayMax = 200;
  a.steps = { { MacroStep::Press, keys::K_2 }, { MacroStep::Press, keys::K_MOUSE_RIGHT }, { MacroStep::Press, keys::K_1 } };

  run(m, 100);
  CHECK(events.empty());
  m.pressed(keys::K_H);
  run(m, 100);
  CHECK(events.empty());

  // in order, each delay inside the range and not always the same
  std::set<uint64_t> gaps;
  for (int round = 0; round < 40; round++) {
    events.clear();
    m.pressed(keys::K_G);
    run(m, 1200);
    CHECK(events.size() == 6 && allUp());
    if (events.size() != 6) break;
    CHECK(events[0].key == keys::K_2 && events[2].key == keys::K_MOUSE_RIGHT && events[4].key == keys::K_1);
    for (int i : { 1, 3 }) {
      const uint64_t gap = events[i + 1].at - events[i].at;
      CHECK(gap >= 100 && gap <= 205);
      gaps.insert(gap);
    }
    CHECK(events[1].at - events[0].at >= 50);
  }
  CHECK(gaps.size() > 5 && *gaps.begin() < 125 && *gaps.rbegin() > 175);

  // a step with its own delay; the others keep the macro's
  m.find(id)->steps[0].delayMin = 300; m.find(id)->steps[0].delayMax = 340;
  for (int round = 0; round < 20; round++) {
    events.clear();
    m.pressed(keys::K_G);
    run(m, 1500);
    CHECK(events.size() == 6);
    if (events.size() != 6) break;
    const uint64_t own = events[2].at - events[1].at, other = events[4].at - events[3].at;
    CHECK(own >= 300 && own <= 345 && other >= 100 && other <= 205);
  }
  m.find(id)->steps[0].delayMin = m.find(id)->steps[0].delayMax = 0; // none at all is a delay too
  events.clear();
  m.pressed(keys::K_G);
  run(m, 1500);
  CHECK(events.size() == 6 && events[2].at - events[1].at <= 5);
  m.find(id)->steps[0].delayMin = m.find(id)->steps[0].delayMax = -1;

  // conditions: every one of them has to be true
  m.find(id)->conditions = { { 1, "Ender Pearl" }, { MacroCondition::kAnySlot, "minecraft:totem_of_undying" }, { 0, "empty" } };
  auto starts = [&] { events.clear(); m.pressed(keys::K_G); run(m, 1200); return !events.empty(); };
  CHECK(!starts());
  put(1, "minecraft:ender_pearl");
  CHECK(!starts());
  put(7, "minecraft:totem_of_undying");
  CHECK(starts());
  put(0, "minecraft:stone");
  CHECK(!starts());
  put(0, "");
  put(1, ""); put(2, "minecraft:ender_pearl"); // the right item in the wrong slot
  CHECK(!starts());
  m.find(id)->conditions = { { 1, "" } }; // not finished yet
  CHECK(!starts());
  m.find(id)->conditions.clear();

  // a screen: does not start, and a press from then is forgotten
  events.clear();
  m.pressed(keys::K_G);
  run(m, 100, true);
  run(m, 500);
  CHECK(events.empty());
  // a screen in the middle: stops at once, everything let go
  m.find(id)->steps = { { MacroStep::Hold, keys::K_W }, { MacroStep::Hold, keys::K_LEFT_SHIFT }, { MacroStep::Wait, 0, 2000 }, { MacroStep::Press, keys::K_1 } };
  m.pressed(keys::K_G);
  run(m, 600);
  CHECK(events.size() == 2 && !allUp() && m.running(id));
  run(m, 5, true);
  CHECK(events.size() == 4 && allUp() && !m.running(id));
  run(m, 3000);
  CHECK(events.size() == 4);

  // held keys end with the macro, but not one the player holds
  events.clear();
  fingers = { keys::K_W };
  m.pressed(keys::K_G);
  run(m, 3500);
  int ups = 0;
  for (auto& e : events) if (!e.down) { ups++; CHECK(e.key != keys::K_W); }
  CHECK(ups == 2 && !m.running(id));
  fingers.clear();

  // repeats while the key is held; a second press does not start it twice; switching it off ends it
  Macro* r = m.find(id);
  r->steps = { { MacroStep::Press, keys::K_SPACE } };
  r->delayMin = r->delayMax = 50;
  r->repeat = true;
  events.clear();
  fingers = { keys::K_G };
  m.pressed(keys::K_G);
  m.pressed(keys::K_G);
  run(m, 1000);
  const size_t many = events.size();
  CHECK(many > 12 && many < 24);
  fingers.clear();
  run(m, 300);
  CHECK(!m.running(id) && allUp());
  fingers = { keys::K_G };
  m.pressed(keys::K_G);
  run(m, 100);
  m.remove(id);
  run(m, 100);
  CHECK(allUp() && !m.running(id));
  fingers.clear();

  // saved with the profile
  fs::remove_all(dataDir() / "configs");
  Macro& s = client().macros.add();
  s.name = "Pearl"; s.key = keys::K_G; s.enabled = false; s.repeat = true; s.delayMin = 30; s.delayMax = 90;
  s.steps = { { MacroStep::Press, keys::K_2 }, { MacroStep::Wait, 0, 750 } };
  s.steps[0].delayMin = 0; s.steps[0].delayMax = 250;
  s.conditions = { { 1, "ender_pearl" } };
  client().saveConfig("macros");
  client().macros.list.clear();
  client().saveConfig("none");
  CHECK(client().loadConfig("macros") && client().macros.list.size() == 1);
  if (client().macros.list.size() == 1) {
    const Macro& l = client().macros.list[0];
    CHECK(l.name == "Pearl" && l.key == keys::K_G && !l.enabled && l.repeat && l.delayMin == 30 && l.delayMax == 90);
    CHECK(l.steps.size() == 2 && l.steps[0].key == keys::K_2 && l.steps[1].kind == MacroStep::Wait && l.steps[1].wait == 750);
    CHECK(l.steps[0].delayMin == 0 && l.steps[0].delayMax == 250 && !l.steps[1].ownDelay());
    CHECK(l.conditions.size() == 1 && l.conditions[0].slot == 1 && l.conditions[0].item == "ender_pearl");
  }
  CHECK(client().loadConfig("none") && client().macros.list.empty());
  // damaged entries cannot do harm
  client().macros.load(nlohmann::json::parse(R"([1,{"name":5,"min":900,"max":-4,"key":99999,"steps":[{"kind":77,"key":-3,"min":80,"max":-9},{"max":70},"x"],"if":[{"slot":400}]}])"));
  CHECK(client().macros.list.size() == 1);
  const Macro& d = client().macros.list[0];
  CHECK(d.delayMin == 900 && d.delayMax == 900 && d.key == 511 && d.steps.size() == 2 && d.steps[0].delayMin == 80 && d.steps[0].delayMax == 80 && !d.steps[1].ownDelay() && d.steps[0].kind == MacroStep::Wait && d.conditions[0].slot == MacroCondition::kAnySlot);

  std::printf("%s\n", failures ? "FAILED" : "macros ok");
  return failures != 0;
}
