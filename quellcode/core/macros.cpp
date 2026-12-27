#include "core/macros.h"
#include "core/keys.h"
#include <algorithm>

namespace grinch {

static constexpr int kTap = 50; // ms a key stays down: one tick, so that nothing can miss it
static constexpr size_t kMost = 64;

std::string itemPath(const std::string& typed) {
  std::string s = lower(trim(typed));
  if (s.rfind("minecraft:", 0) == 0) s.erase(0, 10);
  std::replace(s.begin(), s.end(), ' ', '_');
  return s;
}

bool macroAllowed(const Macro& m, const PlayerInfo& self) {
  auto matches = [&](const std::string& item, int slot) {
    const ItemStackInfo& s = self.hotbar[slot];
    const bool none = s.empty || s.itemName.empty();
    return item == "empty" || item == "air" ? none : !none && itemPath(s.itemName) == item;
  };
  for (auto& c : m.conditions) {
    const std::string item = itemPath(c.item);
    if (item.empty()) return false;
    bool ok = false;
    if (c.slot >= 0 && c.slot < 9) ok = matches(item, c.slot);
    else for (int i = 0; i < 9 && !ok; i++) ok = matches(item, i);
    if (!ok) return false;
  }
  return true;
}

Macro& Macros::add() {
  Macro m;
  m.id = nextId_++;
  auto taken = [&](const std::string& n) { return std::any_of(list.begin(), list.end(), [&](const Macro& o) { return o.name == n; }); };
  for (size_t n = list.size() + 1; m.name.empty() || taken(m.name); n++) m.name = "Macro " + std::to_string(n);
  list.push_back(std::move(m));
  return list.back();
}
void Macros::remove(int id) {
  list.erase(std::remove_if(list.begin(), list.end(), [&](const Macro& m) { return m.id == id; }), list.end());
}
Macro* Macros::find(int id) {
  for (auto& m : list) if (m.id == id) return &m;
  return nullptr;
}
bool Macros::running(int id) const {
  return std::any_of(runs_.begin(), runs_.end(), [&](const Run& r) { return r.id == id; });
}

nlohmann::json Macros::save() const {
  nlohmann::json out = nlohmann::json::array();
  for (auto& m : list) {
    nlohmann::json steps = nlohmann::json::array(), conditions = nlohmann::json::array();
    for (auto& s : m.steps) {
      steps.push_back({ { "kind", s.kind }, { "key", s.key }, { "wait", s.wait } });
      if (s.ownDelay()) { steps.back()["min"] = s.delayMin; steps.back()["max"] = s.delayMax; }
    }
    for (auto& c : m.conditions) conditions.push_back({ { "slot", c.slot }, { "item", c.item } });
    out.push_back({ { "name", m.name }, { "on", m.enabled }, { "key", m.key }, { "repeat", m.repeat }, { "min", m.delayMin },
                    { "max", m.delayMax }, { "steps", std::move(steps) }, { "if", std::move(conditions) } });
  }
  return out;
}

void Macros::load(const nlohmann::json& j) {
  list.clear();
  if (!j.is_array()) return;
  auto number = [](const nlohmann::json& o, const char* k, int fallback, int lo, int hi) {
    return o.contains(k) && o[k].is_number() ? (int)std::clamp(o[k].get<double>(), (double)lo, (double)hi) : fallback;
  };
  auto flag = [](const nlohmann::json& o, const char* k, bool fallback) { return o.contains(k) && o[k].is_boolean() ? o[k].get<bool>() : fallback; };
  auto str = [](const nlohmann::json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
  for (auto& e : j) {
    if (!e.is_object() || list.size() >= kMost) continue;
    Macro& m = add();
    if (std::string n = str(e, "name"); !n.empty()) m.name = n;
    m.enabled = flag(e, "on", true);
    m.key = number(e, "key", 0, 0, 511);
    m.repeat = flag(e, "repeat", false);
    m.delayMin = number(e, "min", 40, 0, 5000);
    m.delayMax = std::max(m.delayMin, number(e, "max", 80, 0, 5000));
    if (e.contains("steps") && e["steps"].is_array())
      for (auto& s : e["steps"])
        if (s.is_object() && m.steps.size() < kMost) {
          MacroStep step{ number(s, "kind", 0, 0, MacroStep::KindCount - 1), number(s, "key", 0, 0, 511), number(s, "wait", 500, 0, 60000) };
          step.delayMin = number(s, "min", -1, 0, 5000);
          if (step.delayMin >= 0) step.delayMax = std::max(step.delayMin, number(s, "max", step.delayMin, 0, 5000));
          m.steps.push_back(step);
        }
    if (e.contains("if") && e["if"].is_array())
      for (auto& c : e["if"])
        if (c.is_object() && m.conditions.size() < kMost)
          m.conditions.push_back({ number(c, "slot", 0, 0, MacroCondition::kAnySlot), str(c, "item") });
  }
}

void Macros::pressed(int key) {
  if (key > 0 && pressed_.size() < kMost) pressed_.push_back(key);
}

void Macros::frame(uint64_t now, bool blocked, const PlayerInfo& self, const std::function<bool(int)>& physical,
                   const std::function<void(int, bool)>& send) {
  // a key the player holds down stays down
  auto release = [&](int key) { if (key && !physical(key)) send(key, false); };
  auto stop = [&](Run& r) {
    release(r.tapped);
    r.tapped = 0;
    std::vector<int> held = std::move(r.held);
    r.held.clear();
    for (int k : held) release(k);
  };

  const std::vector<int> keys = std::move(pressed_);
  pressed_.clear();
  if (blocked) {
    std::vector<Run> runs = std::move(runs_);
    runs_.clear();
    for (auto& r : runs) stop(r);
    return;
  }
  for (int k : keys)
    for (auto& m : list)
      if (m.enabled && m.key == k && !m.steps.empty() && !running(m.id) && macroAllowed(m, self))
        runs_.push_back({ m.id, k, 0, now, 0, {} });

  // one event per macro and frame: the game sees them one after the other
  for (size_t i = 0; i < runs_.size();) {
    Run& r = runs_[i];
    const Macro* m = find(r.id);
    bool done = !m || !m->enabled;
    if (!done && now >= r.due) {
      // after the step that was just done
      auto delay = [&] {
        const MacroStep* s = r.at && r.at <= m->steps.size() ? &m->steps[r.at - 1] : nullptr;
        const bool own = s && s->ownDelay();
        const int lo = own ? s->delayMin : m->delayMin, hi = own ? s->delayMax : m->delayMax;
        return (uint64_t)rng_.irange(lo, std::max(lo, hi));
      };
      if (r.tapped) {
        release(r.tapped);
        r.tapped = 0;
        r.due = now + delay();
      } else if (r.at >= m->steps.size()) {
        done = !m->repeat || !physical(r.trigger) || !macroAllowed(*m, self);
        if (!done) { stop(r); r.at = 0; }
      } else {
        const MacroStep s = m->steps[r.at++];
        if (s.kind == MacroStep::Wait) r.due = now + (uint64_t)s.wait;
        else if (s.key) {
          if (s.kind == MacroStep::Release) {
            r.held.erase(std::remove(r.held.begin(), r.held.end(), s.key), r.held.end());
            send(s.key, false);
            r.due = now + delay();
          } else if (s.kind == MacroStep::Hold) {
            r.held.push_back(s.key);
            send(s.key, true);
            r.due = now + delay();
          } else {
            r.tapped = s.key;
            send(s.key, true);
            r.due = now + kTap;
          }
        }
      }
    }
    if (done) { stop(r); runs_.erase(runs_.begin() + (long)i); } else i++;
  }
}

} // namespace grinch
