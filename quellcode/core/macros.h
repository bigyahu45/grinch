// Macros the player makes: one key starts a list of key presses.
// The steps go to the game as real key events (internal/glfw_input.cpp), so whatever a key does in the
// controls happens, other mods' keys included. Nothing runs while any screen is open.
#pragma once
#include "core/game.h"
#include "core/util.h"
#include "nlohmann/json.hpp"
#include <functional>
#include <string>
#include <vector>

namespace grinch {

struct MacroStep {
  enum Kind : int { Press, Hold, Release, Wait, KindCount };
  int kind = Press;
  int key = 0;     // GLFW code, or keys::K_MOUSE_LEFT / RIGHT / MIDDLE
  int wait = 500;  // ms, Wait only
  int delayMin = -1, delayMax = -1; // ms after this step; -1: as the macro says
  bool ownDelay() const { return delayMin >= 0 && delayMax >= delayMin; }
};
struct MacroCondition {
  int slot = 0;     // 0-8, kAnySlot
  std::string item; // "ender_pearl"; "empty" for an empty slot; nothing chosen yet: never true
  static constexpr int kAnySlot = 9;
};
struct Macro {
  int id = 0; // this session only
  std::string name;
  bool enabled = true;
  int key = 0;
  bool repeat = false;            // again and again while the key is held
  int delayMin = 40, delayMax = 80; // ms between two steps, picked anew each time; a step can have its own
  std::vector<MacroStep> steps;
  std::vector<MacroCondition> conditions; // all of them
};

std::string itemPath(const std::string& typed); // "Ender Pearl", "minecraft:ender_pearl" -> "ender_pearl"
bool macroAllowed(const Macro& m, const PlayerInfo& self);

class Macros {
public:
  std::vector<Macro> list;

  Macro& add();
  void remove(int id);
  Macro* find(int id);

  nlohmann::json save() const;
  void load(const nlohmann::json& j); // replaces the list; skips what it cannot read

  // A key was pressed in the game. The macro starts with the next frame, once it is clear that no screen is open.
  void pressed(int key);
  // Once per frame. blocked: a screen, the menu, no world. send(key, down) gives the game the event.
  void frame(uint64_t now, bool blocked, const PlayerInfo& self, const std::function<bool(int)>& physical,
             const std::function<void(int, bool)>& send);
  bool running(int id) const;

private:
  struct Run { int id; int trigger; size_t at; uint64_t due; int tapped; std::vector<int> held; };
  std::vector<Run> runs_;
  std::vector<int> pressed_;
  Rng rng_{ nowUs() };
  int nextId_ = 1;
};

} // namespace grinch
