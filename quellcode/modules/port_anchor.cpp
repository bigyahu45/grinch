// Ported the reference client behaviors: the anchor / crystal / cart combat families plus
// cobweb-placer, anti-web and ghost-place (21 modules).
// Mechanics follow the deobfuscated Java: randomized delay ranges per action,
// hotbar swap + swap-back around each step, damage-gated detonation.
#include "modules/port_helpers.h"
#include "modules/own_liquids.h"
#include <cmath>
#include <map>
#include <set>

namespace grinch::bh::pfx {
using namespace grinch;

#define REGISTER_BEHAVIOR(cls, id) \
  static const bool s_reg_##cls = \
    grinch::Behavior::registerBehavior(id, [] { return std::unique_ptr<grinch::Behavior>(new cls()); })

// Anchor blocks we placed (feet-cell coords), for "Only Own Anchors".
inline std::map<uint64_t, Vec3>& ownAnchors() { static std::map<uint64_t, Vec3> s; return s; }
inline uint64_t cellKey(const Vec3& c) {
  return ((uint64_t)(uint32_t)c.x << 40) ^ ((uint64_t)(uint32_t)c.y << 20) ^ (uint64_t)(uint32_t)c.z;
}
inline void markOwnAnchor(const Vec3& c) { ownAnchors()[cellKey(c)] = c; }
inline bool isOwnAnchor(const Vec3& c) { return ownAnchors().count(cellKey(c)) > 0; }
// An anchor we just detonated still reads as an anchor until the server's answer
// arrives (a ping in internal, longer in the agent modes): clicking it again with
// glowstone would drop a stray block into the empty cell.
inline std::map<uint64_t, uint64_t>& explodedAt() { static std::map<uint64_t, uint64_t> m; return m; }
inline void markExploded(const Vec3& c) {
  auto& m = explodedAt();
  if (m.size() > 64) m.clear();
  m[cellKey(c)] = nowMs();
}
inline bool recentlyExploded(const Vec3& c) {
  auto& m = explodedAt();
  auto it = m.find(cellKey(c));
  return it != m.end() && nowMs() - it->second < 800;
}
inline bool anchorAt(Game& g, const Vec3& c) {
  if (recentlyExploded(c)) return false;
  return isId(g.blockNameAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f)), "respawn_anchor");
}
// 1 = respawn anchor, 0 = something else, -1 = not known yet (agent modes: the
// game has not answered for a cell we just changed). Callers retry on -1.
inline int anchorState(Game& g, const Vec3& c) {
  if (recentlyExploded(c)) return 0;
  int i = g.blockIndexAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f), {"respawn_anchor", "minecraft:respawn_anchor"});
  return i >= 0 ? 1 : (i == -2 ? -1 : 0);
}
inline bool lookPlaceCell(Game& g, const GameSnapshot& s, Vec3& out);
// Anchors YOU place by hand count as own too ("Only Own" used to mean only the
// ones our modules placed, so hand-placed anchors were never covered/exploded).
// A right click holding an anchor snapshots the anchors around; any new one in
// the next 1.5 s is yours. Every anchor module with an Only Own setting calls this.
inline void trackManualAnchors(Game& g, const GameSnapshot& s) {
  static uint64_t clickAt = 0;
  static bool wasDown = false;
  static std::set<uint64_t> before;
  bool down = client().mouseDown(1) && holdingLike(s.self, "respawn_anchor");
  auto scan = [&](auto fn) {
    Vec3 base = blockCoord(s.self.pos);
    for (int dy = -2; dy <= 2; dy++)
      for (int dx = -5; dx <= 5; dx++)
        for (int dz = -5; dz <= 5; dz++) {
          Vec3 c(base.x + dx, base.y + dy, base.z + dz);
          if (anchorState(g, c) == 1) fn(c);
        }
  };
  // the game may have placed it before this tick sees the click: remember where it would go
  static Vec3 aimed;
  static bool haveAimed = false;
  for (auto it = ownAnchors().begin(); it != ownAnchors().end();) // gone: the next anchor there may be someone else's
    it = g.blockIndexAt(it->second + Vec3(.5f, .5f, .5f), {"respawn_anchor", "minecraft:respawn_anchor"}) == -1 ? ownAnchors().erase(it) : std::next(it);
  if (!client().mouseDown(1)) haveAimed = holdingLike(s.self, "respawn_anchor") && lookPlaceCell(g, s, aimed);
  if (clickAt && haveAimed && nowMs() - clickAt < 1500 && anchorState(g, aimed) == 1) markOwnAnchor(aimed);
  if (down && !wasDown) { // fresh right click with an anchor in hand
    before.clear();
    scan([&](const Vec3& c) { before.insert(cellKey(c)); });
    clickAt = nowMs();
  }
  wasDown = down;
  if (clickAt && nowMs() - clickAt < 1500)
    scan([&](const Vec3& c) { if (!before.count(cellKey(c))) markOwnAnchor(c); });
}
inline bool obbyAt(Game& g, const Vec3& c) {
  std::string n = g.blockNameAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f));
  return isId(n, "obsidian") || isId(n, "bedrock");
}
inline bool airAt(Game& g, const Vec3& c) {
  return g.blockNameAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f)).empty();
}
inline std::string itemAt(Game& g, const Vec3& c) {
  return g.blockNameAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f));
}
// A full block cannot go where a player stands: the server refuses it and the
// cell stays empty, so a module would try the same spot forever.
inline bool cellHasPlayer(const GameSnapshot& s, const Vec3& c) {
  auto overlaps = [&](const Vec3& feet, float width, float height) {
    float hw = width * 0.5f;
    return feet.x + hw > c.x && feet.x - hw < c.x + 1.f && feet.z + hw > c.z && feet.z - hw < c.z + 1.f &&
           feet.y + height > c.y && feet.y < c.y + 1.f;
  };
  if (overlaps(s.self.pos, 0.6f, 1.8f)) return true;
  for (auto& e : s.entities)
    if (e.kind == EntKind::Player && !e.dead && overlaps(e.pos, e.size.x, e.size.y)) return true;
  return false;
}
// A cover block must not be placed against the anchor it covers: a glowstone click
// on an anchor charges it instead of placing anything.
inline bool coverPlaceable(Game& g, const Vec3& cell, const Vec3& anchor) {
  PlaceTarget t;
  return placeVia(g, cell, t) && !(t.block.x == anchor.x && t.block.y == anchor.y && t.block.z == anchor.z);
}
// the free cell in front of the first block the look ray hits (where a place lands)
inline bool lookPlaceCell(Game& g, const GameSnapshot& s, Vec3& out) {
  Vec3 dir = mcLookDir(s.self.yaw, s.self.pitch);
  Vec3 prev = blockCoord(s.self.eye);
  for (float t = 0.05f; t <= 4.5f; t += 0.05f) {
    Vec3 c = blockCoord(s.self.eye + dir * t);
    if (c.x == prev.x && c.y == prev.y && c.z == prev.z) continue;
    if (solidAt(g, c)) { out = prev; return airAt(g, prev); }
    prev = c;
  }
  return false;
}
// Would this anchor's blast kill us? A totem in the offhand or in the slot we explode with survives it.
inline bool anchorKills(Game& g, const GameSnapshot& s, const Vec3& c, const std::string& explodeItem) {
  if (contains(s.self.offhand.itemName, "totem_of_undying") || contains(explodeItem, "totem_of_undying")) return false;
  return blastDamage(g, s, Vec3(c.x + .5f, c.y + .5f, c.z + .5f), kPowerAnchor, blastSelf(s)) >= s.self.health + s.self.absorption;
}
inline bool inUseReach(const GameSnapshot& s, const Vec3& c) {
  return s.self.eye.distTo(Vec3(c.x + .5f, c.y + 1.f, c.z + .5f)) <= 4.5f;
}
inline int chargeOf(Game& g, const Vec3& c) { return g.anchorChargeAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f)); }
// Glowstone in hand would only add a charge: change to any other slot first. False = not there yet.
inline bool handForExplode(Game& g, const GameSnapshot& s, const void* owner) {
  if (!holdingLike(s.self, "glowstone")) return true;
  for (int i = 0; i < 9; i++)
    if (!contains(s.self.hotbar[i].itemName, "glowstone")) { invq::hold(g, s.self, i, 600, owner); break; }
  return false;
}
// Right-click a block cell center on its top face (anchor charge / detonate / cart steps).
inline void useOnTop(Game& g, const Vec3& c) { g.useItemOn(Vec3(c.x + .5f, c.y + 1.f, c.z + .5f), c, 1); }

// Somebody else's pearl? One that first showed up at our own eye is ours.
inline bool enemyPearl(const GameSnapshot& s, const EntityInfo& e) {
  static std::map<uint64_t, bool> own;
  if (e.dead || e.kind != EntKind::Projectile || !contains(lower(e.typeName), "pearl")) return false;
  auto it = own.find(e.handle);
  if (it == own.end()) {
    float mine = s.self.eye.distTo(e.pos), theirs = 1e9f;
    for (auto& p : s.entities)
      if (p.kind == EntKind::Player) theirs = std::min(theirs, Vec3(p.pos.x, p.pos.y + p.size.y * .9f, p.pos.z).distTo(e.pos));
    if (own.size() > 64) own.clear();
    it = own.emplace(e.handle, e.ageTicks < 5 && mine < 5.f && mine < theirs).first;
  }
  return !it->second;
}

// Swap helper: switch to a hotbar item through the shared inventory manager, so
// modules take turns on the hotbar instead of fighting over it (the reference's
// InvManager discipline: one real switch per window, original slot restored by
// release/housekeep). prevSlot mirrors the player's real pre-swap slot for
// callers that read it as a "currently swapped" flag.
struct Swapper {
  int prevSlot = -1;
  bool swapTo(Game& g, const PlayerInfo& p, const char* frag, uint64_t revertMs = 600) {
    int idx = hotbarFind(p, frag);
    if (idx < 0) return false;
    prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : p.hotbarIndex;
    return invq::hold(g, p, idx, revertMs, this);
  }
  void back(Game& g, const PlayerInfo& p) {
    if (prevSlot < 0) return;
    invq::release(g, p);
    prevSlot = -1;
  }
  // swap-back off: stay on the item (no auto-revert later)
  void keep() {
    if (prevSlot < 0) return;
    invq::keep();
    prevSlot = -1;
  }
  void finish(Game& g, const PlayerInfo& p, bool swapBack) { swapBack ? back(g, p) : keep(); }
};

// The 26 cells around a position, feet level first (the reference's candidate ring).
inline std::vector<Vec3> ringCells(const Vec3& feet, int r) {
  std::vector<Vec3> out;
  Vec3 base = blockCoord(feet);
  for (int dy = 0; dy <= 1; dy++)
    for (int dx = -r; dx <= r; dx++)
      for (int dz = -r; dz <= r; dz++) {
        if (std::abs(dx) + std::abs(dz) > r + (r > 1 ? 1 : 0)) continue;
        out.push_back(Vec3(base.x + dx, base.y + dy, base.z + dz));
      }
  return out;
}

// ============================================================ Anchor Placer
namespace {
struct AnchorPlacerB : Behavior {
  Timer delay_;
  bool placed_ = false;
  void onEnable(Module&) override { delay_.reset(); placed_ = false; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!delay_.elapsed(rangeMs(m, "anchor-placer-delay"))) return;
    Vec3 cell;
    if (!lookPlaceCell(g, s, cell) || cellHasPlayer(s, cell)) return; // where your crosshair lands (reference: the crosshair block)
    Swapper sw;
    if (m.enumVal("anchor-placer-swap") == "Swap") {
      if (!sw.swapTo(g, s.self, "respawn_anchor")) return;
    } else if (!holdingLike(s.self, "respawn_anchor")) return;
    bool silent = m.bval("anchor-placer-silent-aim");
    if (silent) { // face the spot for the place, camera put back right after
      Vec3 c = Vec3(cell.x + .5f, cell.y + .5f, cell.z + .5f);
      float yaw, pitch; anglesTo(s.self.eye, c, yaw, pitch);
      if (!silentFovOk(s, yaw, m.fval("anchor-placer-silent-aim-fov"))) { // outside the Silent Aim FOV
        sw.finish(g, s.self, m.bval("anchor-placer-swap-back"));
        return;
      }
      aimAction(yaw, pitch);
    }
    bool placedNow = placeAt(g, cell);
    if (silent) silentRestore(s);
    if (placedNow) {
      markOwnAnchor(cell);
      placed_ = true;
      delay_.reset();
      sw.finish(g, s.self, m.bval("anchor-placer-swap-back"));
      if (m.enumVal("anchor-placer-fire-mode") == "One-Shot" && placed_) m.setEnabled(false);
    } else sw.finish(g, s.self, m.bval("anchor-placer-swap-back"));
  }
};
REGISTER_BEHAVIOR(AnchorPlacerB, "anchor-placer");
} // namespace

// ============================================================ Anchor Exploder
namespace {
struct AnchorExploderB : Behavior {
  // click the anchor's top face; silent = aimed at it for the click only
  bool silentUse(Game& g, const GameSnapshot& s, const Module& m, bool silent) {
    if (!silent) { useOnTop(g, anchor_); return true; }
    float yaw, pitch;
    anglesTo(s.self.eye, Vec3(anchor_.x + .5f, anchor_.y + 1.f, anchor_.z + .5f), yaw, pitch);
    if (!silentFovOk(s, yaw, m.fval("anchor-exploder-silent-aim-fov"))) return false;
    aimAction(yaw, pitch);
    useOnTop(g, anchor_);
    silentRestore(s);
    return true;
  }
  Timer step_;
  enum Phase { Idle, Charge, Boom } phase_ = Idle;
  Vec3 anchor_;
  void onEnable(Module&) override { phase_ = Idle; step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (s.inGame) trackManualAnchors(g, s);
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "anchor-exploder-delay"))) return;
    if (phase_ == Idle) {
      // find the nearest anchor cell within 6 blocks of us or of an enemy
      Vec3 base = blockCoord(s.self.pos);
      const EntityInfo* t = playerTarget(s, 8.f);
      if (t) base = blockCoord(t->pos);
      for (auto& c : ringCells(base, 3)) {
        if (!anchorAt(g, c)) continue;
        if (m.bval("anchor-exploder-only-own-anchors") && !isOwnAnchor(c)) continue;
        if (!inUseReach(s, c)) continue;
        anchor_ = c; phase_ = Charge; step_.reset();
        if (grinchDebugOn()) dlogf("exploder: found anchor %.0f %.0f %.0f", c.x, c.y, c.z);
        return;
      }
      return;
    }
    if (!inUseReach(s, anchor_)) { phase_ = Idle; return; } // walked away
    if (phase_ == Charge) {
      { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; return; } }
      if (m.bval("anchor-exploder-glowstone") && chargeOf(g, anchor_) <= 0) { // one charge is enough
        Swapper sw;
        if (m.enumVal("anchor-exploder-glowstone-swap") == "Swap") {
          if (!sw.swapTo(g, s.self, "glowstone")) {
            if (grinchDebugOn()) dlogf("exploder: glowstone swap failed (hotbar slot %d, held '%s')", hotbarFind(s.self, "glowstone"), s.self.heldName.c_str());
            return;
          }
        }
        if (!silentUse(g, s, m, m.bval("anchor-exploder-silent-aim-glowstone"))) { // outside the Silent Aim FOV
          sw.finish(g, s.self, m.bval("anchor-exploder-glowstone-swap-back"));
          return;
        }
        sw.finish(g, s.self, m.bval("anchor-exploder-glowstone-swap-back"));
      }
      phase_ = Boom; step_.reset();
      return;
    }
    // Boom
    { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; return; } }
    if (m.bval("anchor-exploder-explode-damage-tick")) {
      const EntityInfo* t = playerTarget(s, 6.f);
      if (t && t->hurtTime > 0) return; // enemy still invulnerable, hold fire
    }
    if (!m.bval("anchor-exploder-explode")) { phase_ = Idle; return; }
    if (chargeOf(g, anchor_) == 0) { phase_ = Idle; return; } // nothing to explode yet
    {
      Swapper sw;
      int slot = (int)m.fval("anchor-exploder-explode-slot") - 1;
      bool swap = m.enumVal("anchor-exploder-explode-swap") == "Swap" && slot >= 0 && slot < 9;
      if (anchorKills(g, s, anchor_, swap ? s.self.hotbar[slot].itemName : s.self.heldName)) return; // hold until we are safe
      if (!swap && holdingLike(s.self, "glowstone")) return; // would only add a charge
      if (swap && slot != s.self.hotbarIndex) {
        sw.prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
        if (!invq::hold(g, s.self, slot)) return; // switch pending: retry next tick
      }
      if (!silentUse(g, s, m, m.bval("anchor-exploder-silent-aim-explode"))) return; // outside the Silent Aim FOV
      markExploded(anchor_);
      sw.finish(g, s.self, m.bval("anchor-exploder-explode-swap-back"));
    }
    phase_ = Idle; step_.reset();
    if (m.bval("anchor-exploder-disable-after-explode")) m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(AnchorExploderB, "anchor-exploder");
} // namespace

// ============================================================ Anchor Macro
namespace {
struct AnchorMacroB : Behavior {
  KeyEdge place_;
  Timer step_;
  enum Phase { Idle, Place, Charge, Boom } phase_ = Idle;
  Vec3 anchor_;
  bool byKey_ = false; // this one was started with Place Bind
  void onEnable(Module&) override { phase_ = Idle; step_.reset(); }
  // the anchor under the crosshair
  static bool lookAnchor(Game& g, const GameSnapshot& s, Vec3& out) {
    Vec3 dir = mcLookDir(s.self.yaw, s.self.pitch), prev(0, 1e9f, 0);
    for (float t = 0.05f; t <= 4.5f; t += 0.05f) {
      Vec3 c = blockCoord(s.self.eye + dir * t);
      if (c.x == prev.x && c.y == prev.y && c.z == prev.z) continue;
      prev = c;
      if (solidAt(g, c)) { out = c; return anchorAt(g, c); }
    }
    return false;
  }
  // Item for a step. None: waits until you hold it; Swap / Silent: switches to it.
  // 1 ready, 0 not yet, -1 there is none
  static int ready(Module& m, Game& g, const GameSnapshot& s, const char* setting, const char* item, Swapper& sw) {
    if (m.enumVal(setting) == "None") return holdingLike(s.self, item) ? 1 : 0;
    if (hotbarFind(s.self, item) < 0) return -1;
    return sw.swapTo(g, s.self, item) ? 1 : 0;
  }
  static void finish(Module& m, Game& g, const GameSnapshot& s, const char* setting, const char* backSetting, Swapper& sw) {
    sw.finish(g, s.self, m.enumVal(setting) == "Silent" || m.bval(backSetting)); // Silent: back in the same tick
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    trackManualAnchors(g, s);
    int bind = m.kval("anchor-macro-place-bind");
    bool pressed = bind && place_.pressed(bind);
    if (phase_ == Idle) {
      Vec3 cell;
      if (lookAnchor(g, s, cell)) { // one that stands already: charge and explode it
        if (m.bval("anchor-macro-only-own-anchors") && !isOwnAnchor(cell)) return;
        if (chargeOf(g, cell) > 0) phase_ = Boom;
        else if (m.bval("anchor-macro-glowstone") && !m.bval("anchor-macro-only-on-place-bind")) phase_ = Charge;
        else return;
        anchor_ = cell; byKey_ = false; step_.reset();
        return;
      }
      if (!m.bval("anchor-macro-place") || !(bind == 0 || pressed)) return;
      if (!lookPlaceCell(g, s, cell) || cellHasPlayer(s, cell)) return;
      anchor_ = cell; byKey_ = pressed;
      phase_ = Place; step_.reset();
    }
    if (!step_.elapsed(rangeMs(m, "anchor-macro-delay"))) return;
    if (phase_ == Place) {
      Swapper sw;
      int r = ready(m, g, s, "anchor-macro-place-swap", "respawn_anchor", sw);
      if (r < 0 || (r == 0 && m.enumVal("anchor-macro-place-swap") == "None")) { phase_ = Idle; return; }
      if (r == 0) return; // switch pending: retry
      bool placed = placeAt(g, anchor_);
      if (placed) markOwnAnchor(anchor_);
      finish(m, g, s, "anchor-macro-place-swap", "anchor-macro-place-swap-back", sw);
      phase_ = placed ? Charge : Idle; step_.reset();
      return;
    }
    // you have to change the item yourself with None, or never do: give up after a while
    if (step_.elapsed(3000) || !inUseReach(s, anchor_)) { phase_ = Idle; return; }
    { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; return; } }
    if (phase_ == Charge) {
      if (m.bval("anchor-macro-glowstone") && chargeOf(g, anchor_) <= 0) {
        Swapper sw;
        int r = ready(m, g, s, "anchor-macro-glowstone-swap", "glowstone", sw);
        if (r < 0) { phase_ = Idle; return; }
        if (r == 0) return;
        useOnTop(g, anchor_);
        finish(m, g, s, "anchor-macro-glowstone-swap", "anchor-macro-glowstone-swap-back", sw);
      }
      phase_ = Boom; step_.reset();
      return;
    }
    if (m.bval("anchor-macro-explode")) {
      if (chargeOf(g, anchor_) == 0) { phase_ = Idle; return; } // nothing to explode
      Swapper sw;
      int slot = (int)m.fval("anchor-macro-explode-slot") - 1;
      bool swap = m.enumVal("anchor-macro-explode-swap") != "None" && slot >= 0 && slot < 9;
      const std::string& item = swap ? s.self.hotbar[slot].itemName : s.self.heldName;
      if (contains(item, "glowstone")) return; // would only add a charge
      // your own key press decides for itself, the automatic part never kills you
      if (!byKey_ && anchorKills(g, s, anchor_, item)) return;
      if (swap && slot != s.self.hotbarIndex) {
        sw.prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
        if (!invq::hold(g, s.self, slot)) return; // switch pending: retry next tick
      }
      useOnTop(g, anchor_);
      markExploded(anchor_);
      finish(m, g, s, "anchor-macro-explode-swap", "anchor-macro-explode-swap-back", sw);
    }
    phase_ = Idle; step_.reset();
  }
};
REGISTER_BEHAVIOR(AnchorMacroB, "anchor-macro");
} // namespace

// ============================================================ Auto Anchor
namespace {
struct AutoAnchorB : Behavior {
  enum Phase { Idle, Place, Cover, Charge, Boom } phase_ = Idle;
  Timer step_; uint64_t target_ = 0, retryAt_ = 0;
  Vec3 anchor_, cover_;
  void onEnable(Module&) override { phase_ = Idle; step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    const EntityInfo* t = byHandle(s, target_);
    if (!t || !isEnemyOf(s, *t, false) || distTo(s, *t) > 8.f ||
        !playerTarget(s, 16.f)) {
      const EntityInfo* nt = playerTarget(s, m.fval("auto-anchor-target-range"));
      if (!nt) { if (phase_ == Idle) return; phase_ = Idle; return; }
      target_ = nt->handle; t = nt; phase_ = Idle;
    }
    switch (phase_) {
    case Idle: {
      if (nowMs() < retryAt_) return;
      if (!step_.elapsed(rangeMs(m, "auto-anchor-place-delay"))) return;
      if (m.bval("auto-anchor-only-existing")) { // reuse an anchor already at their feet
        for (auto& c : ringCells(t->pos, 1))
          if (anchorAt(g, c) && inUseReach(s, c)) { anchor_ = c; phase_ = Charge; step_.reset(); return; }
        return;
      }
      // pick the adjacent cell with the best damage / self-damage trade
      Vec3 best{}; float bestDmg = -1.f;
      for (auto& c : ringCells(t->pos, 1)) {
        PlaceTarget tmp;
        if (!airAt(g, c) || cellHasPlayer(s, c) || !inUseReach(s, c) || !placeVia(g, c, tmp)) continue;
        Vec3 ctr(c.x + .5f, c.y + .5f, c.z + .5f);
        float dmg = blastDamage(g, s, ctr, kPowerAnchor, blastTarget(*t));
        float self = blastDamage(g, s, ctr, kPowerAnchor, blastSelf(s));
        if (dmg < m.fval("auto-anchor-min-damage")) continue;
        if (self > m.fval("auto-anchor-max-self-damage")) continue;
        if (m.bval("auto-anchor-anti-suicide") && self >= s.self.health + s.self.absorption) continue;
        if (dmg - self > bestDmg) { bestDmg = dmg - self; best = c; }
      }
      if (bestDmg < 0.f) return;
      anchor_ = best;
      if (m.bval("auto-anchor-safe-anchor")) { // cover between anchor and us
        Vec3 selfC = blockCoord(s.self.pos);
        Vec3 d = Vec3(selfC.x - anchor_.x, 0, selfC.z - anchor_.z);
        if (d.length() > 0.01f) d = d.normalized();
        cover_ = Vec3(anchor_.x + (int)std::round(d.x), anchor_.y, anchor_.z + (int)std::round(d.z));
        if (!airAt(g, cover_) || cellHasPlayer(s, cover_)) cover_ = Vec3(anchor_.x, anchor_.y + 1, anchor_.z);
      }
      phase_ = Place; step_.reset();
      return;
    }
    case Place: {
      if (!step_.elapsed(rangeMs(m, "auto-anchor-place-delay"))) return;
      if (!airAt(g, anchor_)) { phase_ = Charge; return; } // someone filled it, keep going
      Swapper sw;
      if (hotbarFind(s.self, "respawn_anchor") < 0 && !holdingLike(s.self, "respawn_anchor")) { phase_ = Idle; return; }
      if (!sw.swapTo(g, s.self, "respawn_anchor") && !holdingLike(s.self, "respawn_anchor")) return; // switch pending: retry
      if (m.bval("auto-anchor-rotate-silently")) {
        Vec3 c = Vec3(anchor_.x + .5f, anchor_.y + 1.f, anchor_.z + .5f);
        float yaw, pitch; anglesTo(s.self.eye, c, yaw, pitch);
        aimAction(yaw, pitch);
      }
      bool placedNow = placeAt(g, anchor_);
      if (m.bval("auto-anchor-rotate-silently")) silentRestore(s); // the camera never moves
      if (placedNow) {
        markOwnAnchor(anchor_);
        sw.finish(g, s.self, m.bval("auto-anchor-swap-back"));
        phase_ = m.bval("auto-anchor-safe-anchor") && airAt(g, cover_) ? Cover : Charge;
        step_.reset();
      } else sw.finish(g, s.self, m.bval("auto-anchor-swap-back"));
      return;
    }
    case Cover: {
      if (!step_.elapsed(rangeMs(m, "auto-anchor-place-delay"))) return;
      const char* blk = m.enumVal("auto-anchor-safe-block") == "Obsidian" ? "obsidian" : "glowstone";
      Swapper sw;
      if (hotbarFind(s.self, blk) < 0 && !holdingLike(s.self, blk)) { phase_ = Charge; return; }
      if (!coverPlaceable(g, cover_, anchor_)) { phase_ = Charge; return; }
      if (!sw.swapTo(g, s.self, blk) && !holdingLike(s.self, blk)) return; // switch pending: retry
      placeAt(g, cover_);
      sw.finish(g, s.self, m.bval("auto-anchor-swap-back"));
      phase_ = Charge; step_.reset();
      return;
    }
    case Charge: {
      if (!step_.elapsed(rangeMs(m, "auto-anchor-charge-delay"))) return;
      { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { retryAt_ = nowMs() + 400; phase_ = Idle; return; } } // the place did not land: not again right away
      Swapper sw;
      if (hotbarFind(s.self, "glowstone") < 0 && !holdingLike(s.self, "glowstone")) { phase_ = Idle; return; }
      if (!sw.swapTo(g, s.self, "glowstone") && !holdingLike(s.self, "glowstone")) return; // switch pending: retry
      if (m.bval("auto-anchor-rotate-silently")) {
        Vec3 c = Vec3(anchor_.x + .5f, anchor_.y + 1.f, anchor_.z + .5f);
        float yaw, pitch; anglesTo(s.self.eye, c, yaw, pitch);
        aimAction(yaw, pitch);
      }
      useOnTop(g, anchor_);
      if (m.bval("auto-anchor-rotate-silently")) silentRestore(s);
      sw.finish(g, s.self, m.bval("auto-anchor-swap-back"));
      phase_ = Boom; step_.reset();
      return;
    }
    case Boom: {
      if (!step_.elapsed(rangeMs(m, "auto-anchor-detonate-delay"))) return;
      { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; return; } }
      float self = blastDamage(g, s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), kPowerAnchor,
                                  blastSelf(s));
      if (m.bval("auto-anchor-anti-suicide") && self >= s.self.health + s.self.absorption) return;
      if (t->hurtTime > 0) return; // damage tick
      if (!inUseReach(s, anchor_)) { phase_ = Idle; return; }
      if (!handForExplode(g, s, this)) return; // Swap Back off leaves the glowstone in hand
      useOnTop(g, anchor_);
      markExploded(anchor_);
      phase_ = Idle; step_.reset();
      return;
    }
    }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("auto-anchor-render")) return;
    if (phase_ == Idle) return;
    Vec2 a;
    if (w2s(s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), a))
      dl.rectOutline(Vec2(a.x - 10, a.y - 10), Vec2(a.x + 10, a.y + 10), m.cval("auto-anchor-anchor-color"), 1.5f, 3.f);
    if (phase_ >= Cover) {
      Vec2 c;
      if (w2s(s, Vec3(cover_.x + .5f, cover_.y + .5f, cover_.z + .5f), c))
        dl.rectOutline(Vec2(c.x - 8, c.y - 8), Vec2(c.x + 8, c.y + 8), m.cval("auto-anchor-safe-color"), 1.f, 2.f);
    }
    if (const EntityInfo* t = byHandle(s, target_)) {
      Box3 b = entBox(*t, 0.1f);
      drawBox3D(dl, s, b, m.cval("auto-anchor-target-color"), 1.5f);
    }
  }
};
REGISTER_BEHAVIOR(AutoAnchorB, "auto-anchor");
} // namespace

// ============================================================ Double Anchor
namespace {
struct DoubleAnchorB : Behavior {
  Timer step_;
  KeyEdge bind_;
  Vec3 cell_;
  bool primed_ = false;
  // macro: place -> charge -> explode at the crosshair, Macro Delay between steps
  enum MStage { MIdle, MPlace, MCharge, MExplode } mstage_ = MIdle;
  Vec3 mcell_;
  Timer mstep_, mwait_;
  uint64_t mdelay_ = 0;
  Swapper msw_;

  void mnext(Module& m, MStage st) { mstage_ = st; mstep_.reset(); mdelay_ = rangeMs(m, "double-anchor-macro-delay"); }
  void mend(Game& g, const GameSnapshot& s, Module& m) {
    if (m.bval("double-anchor-macro-swap-back")) msw_.back(g, s.self); else msw_.keep();
    mstage_ = MIdle;
  }
  bool swapFor(Module& m, Game& g, const GameSnapshot& s, const char* item) {
    if (holdingLike(s.self, item)) return true;
    if (m.enumVal("double-anchor-macro-swap") != "Swap") return false; // None: hold it yourself
    if (msw_.prevSlot < 0) return msw_.swapTo(g, s.self, item, 3600000);
    int slot = hotbarFind(s.self, item);
    return slot >= 0 && invq::hold(g, s.self, slot, 3600000, &msw_);
  }

  void tickMacro(Module& m, Game& g, const GameSnapshot& s) {
    int b = m.kval("double-anchor-macro-bind");
    bool pressed = b && bind_.pressed(b);
    bool held = b && client().keyDown(b);
    if (mstage_ == MIdle) {
      if (!pressed && !(held && m.bval("double-anchor-macro-hold-repeat"))) return;
      if (!lookPlaceCell(g, s, mcell_)) return;
      mnext(m, MPlace);
      return;
    }
    if (!mstep_.elapsed(mdelay_)) return;
    switch (mstage_) {
    case MPlace:
      if (!swapFor(m, g, s, "respawn_anchor")) { if (hotbarFind(s.self, "respawn_anchor") < 0) mend(g, s, m); return; }
      if (!placeAt(g, mcell_)) { mend(g, s, m); return; }
      markOwnAnchor(mcell_);
      mnext(m, MCharge);
      return;
    case MCharge: {
      int as = anchorState(g, mcell_);
      if (as < 0) return;                 // not answered yet (agent modes): retry
      if (!as) { mend(g, s, m); return; }  // the place did not land
      if (!swapFor(m, g, s, "glowstone")) { if (hotbarFind(s.self, "glowstone") < 0) mend(g, s, m); return; }
      useOnTop(g, mcell_);
      mnext(m, MExplode);
      mwait_.reset();
      return;
    }
    case MExplode: {
      int as = anchorState(g, mcell_);
      if (as < 0) return;
      if (!as) { mend(g, s, m); return; }
      // Damage Tick: wait (up to Max Wait) for the target's hurt time to clear
      if (m.bval("double-anchor-macro-damage-tick")) {
        const EntityInfo* t = playerTarget(s, m.fval("double-anchor-macro-damage-tick-range"));
        if (t && t->hurtTime > 0 && !mwait_.elapsed((uint64_t)m.fval("double-anchor-macro-damage-tick-max-wait"))) return;
      }
      // explode with the Explode Slot item (a totem there keeps you alive); never glowstone
      int slot = (int)m.fval("double-anchor-macro-explode-slot") - 1;
      if (m.enumVal("double-anchor-macro-swap") == "Swap" && slot >= 0 && slot < 9 && slot != s.self.hotbarIndex) {
        if (msw_.prevSlot < 0) msw_.prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
        if (!invq::hold(g, s.self, slot, 3600000, &msw_)) return;
      } else if (holdingLike(s.self, "glowstone")) return; // would only add a charge
      useOnTop(g, mcell_);
      markExploded(mcell_);
      mend(g, s, m);
      return;
    }
    default: return;
    }
  }

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    trackManualAnchors(g, s);
    tickMacro(m, g, s);
    if (mstage_ != MIdle) return; // the macro owns the hotbar right now
    if (glowPending_) { // Glow Stone: charge the second anchor once it is really there
      if (!step_.elapsed(rangeMs(m, "double-anchor-delay"))) return;
      int as = anchorState(g, glowCell_);
      if (as < 0) return;
      glowPending_ = false;
      if (as == 1) {
        Swapper gs;
        if (gs.swapTo(g, s.self, "glowstone") || holdingLike(s.self, "glowstone")) useOnTop(g, glowCell_);
      }
      return;
    }
    const EntityInfo* t = playerTarget(s, 5.f);
    if (!t) { primed_ = false; return; }
    if (!primed_) {
      // "anchoring" = an anchor of ours right next to their feet (an anchor is a
      // full block: nobody stands INSIDE one)
      const Vec3* first = nullptr;
      auto cells = ringCells(t->pos, 1);
      for (auto& c : cells) if (anchorState(g, c) == 1 && isOwnAnchor(c)) { first = &c; break; }
      if (!first) return;
      if (rng().next01() * 100.f > m.fval("double-anchor-chance")) return;
      primed_ = true; step_.reset();
      cell_ = Vec3(first->x, first->y + 1, first->z); // in the air above the first anchor
      return;
    }
    if (!step_.elapsed(rangeMs(m, "double-anchor-delay"))) return;
    if (!airAt(g, cell_) || cellHasPlayer(s, cell_)) { primed_ = false; return; }
    Swapper sw;
    if (!sw.swapTo(g, s.self, "respawn_anchor") && !holdingLike(s.self, "respawn_anchor")) return;
    if (placeAt(g, cell_)) {
      markOwnAnchor(cell_);
      primed_ = false;
      if (m.bval("double-anchor-glow-stone")) { glowPending_ = true; glowCell_ = cell_; step_.reset(); }
    }
  }
  bool glowPending_ = false;
  Vec3 glowCell_;
};
REGISTER_BEHAVIOR(DoubleAnchorB, "double-anchor");
} // namespace

// ============================================================ Safe Anchor
namespace {
struct SafeAnchorB : Behavior {
  Timer step_;
  struct Covered { Vec3 cell; int placed = 0; };
  std::map<uint64_t, Covered> covered_; // per anchor: how many cover blocks it got
  void onEnable(Module&) override { covered_.clear(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    trackManualAnchors(g, s);
    if (!step_.elapsed(rangeMs(m, "safe-anchor-delay"))) return;
    for (auto it = covered_.begin(); it != covered_.end();)
      it = anchorState(g, it->second.cell) == 0 ? covered_.erase(it) : std::next(it);
    int limit = (int)m.fval("safe-anchor-limit");
    // Legit: only an anchor you look at
    bool legit = m.enumVal("safe-anchor-mode") != "Blatant";
    bool afterCharge = m.enumVal("safe-anchor-when") == "After Charge";
    // find an anchor that would hurt us
    Vec3 best{}; float bestDmg = 0.f;
    for (auto& c : ringCells(s.self.pos, 4)) {
      if (!anchorAt(g, c)) continue;
      if (m.bval("safe-anchor-only-own") && !isOwnAnchor(c)) continue;
      if (legit && s.camera().angleTo(Vec3(c.x + .5f, c.y + .5f, c.z + .5f)) > 45.f) continue;
      float yaw, pitch; anglesTo(s.self.eye, Vec3(c.x + .5f, c.y + .5f, c.z + .5f), yaw, pitch);
      if (!silentFovOk(s, yaw, m.fval("safe-anchor-fov"))) continue;
      auto done = covered_.find(cellKey(c));
      if (done != covered_.end() && done->second.placed >= limit) continue;
      // When: Before Charge covers as soon as it stands; After Charge waits for glowstone
      if (afterCharge && g.anchorChargeAt(Vec3(c.x + .5f, c.y + .5f, c.z + .5f)) < 1) continue;
      float dmg = blastDamage(g, s, Vec3(c.x + .5f, c.y + .5f, c.z + .5f), kPowerAnchor, blastSelf(s));
      if (dmg >= m.fval("safe-anchor-min-damage") && dmg > bestDmg) { bestDmg = dmg; best = c; }
    }
    if (bestDmg <= 0.f) return;
    if (bestDmg <= m.fval("safe-anchor-max-damage")) return; // already soaked enough
    // place a cover block toward ourselves
    Vec3 selfC = blockCoord(s.self.pos);
    Vec3 d = Vec3(selfC.x - best.x, 0, selfC.z - best.z);
    if (d.length() > 0.01f) d = d.normalized();
    Vec3 coverCell(best.x + (int)std::round(d.x), best.y, best.z + (int)std::round(d.z));
    if (!airAt(g, coverCell) || cellHasPlayer(s, coverCell)) coverCell = Vec3(best.x, best.y + 1, best.z);
    if (!airAt(g, coverCell) || cellHasPlayer(s, coverCell) || !coverPlaceable(g, coverCell, best)) return;
    const char* blk = m.enumVal("safe-anchor-block") == "Obsidian" ? "obsidian" : "glowstone";
    Swapper sw;
    if (!sw.swapTo(g, s.self, blk) && !holdingLike(s.self, blk)) return;
    if (placeAt(g, coverCell)) {
      Covered& cv = covered_[cellKey(best)];
      cv.cell = best;
      cv.placed++;
      step_.reset();
      if (m.bval("safe-anchor-swap-back") || m.enumVal("safe-anchor-swap") != "None") sw.back(g, s.self);
    }
  }
};
REGISTER_BEHAVIOR(SafeAnchorB, "safe-anchor");
} // namespace

// ============================================================ Anchor Pearl Catch
namespace {
struct AnchorPearlCatchB : Behavior {
  enum Phase { Idle, Place, Cover, Charge, Boom } phase_ = Idle;
  Timer step_, boom_; uint64_t pearl_ = 0; Vec3 landing_, anchor_, cover_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (phase_ == Idle) {
      const EntityInfo* p = byHandle(s, pearl_);
      if (!p || p->dead) {
        p = nullptr;
        for (auto& e : s.entities) {
          if (!enemyPearl(s, e)) continue;
          if (distTo(s, e) > m.fval("anchor-pearl-catch-scan-range")) continue;
          pearl_ = e.handle; p = &e; break;
        }
      }
      if (!p) return;
      // simulate the pearl's arc with its per-tick velocity
      Vec3 v = p->pos - p->prevPos;
      bool hit = false;
      landing_ = simulateLanding(p->pos, v, 0.03f, 0.f, 120, &hit);
      if (!hit) return;
      if (s.self.pos.distTo(landing_) > m.fval("anchor-pearl-catch-scan-range")) return;
      anchor_ = blockCoord(landing_ + Vec3(0, .05f, 0)); // the hit point lies exactly on the floor
      if (!airAt(g, anchor_) || !inUseReach(s, anchor_)) return;
      float dmg = blastDamage(g, s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), kPowerAnchor, blastPoint(landing_));
      if (dmg < m.fval("anchor-pearl-catch-min-damage")) return;
      float self = blastDamage(g, s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), kPowerAnchor, blastSelf(s));
      if (self > m.fval("anchor-pearl-catch-max-self-damage")) return;
      if (m.bval("anchor-pearl-catch-anti-suicide") && self >= s.self.health) return;
      Vec3 selfC = blockCoord(s.self.pos);
      Vec3 d = Vec3(selfC.x - anchor_.x, 0, selfC.z - anchor_.z);
      if (d.length() > 0.01f) d = d.normalized();
      cover_ = Vec3(anchor_.x + (int)std::round(d.x), anchor_.y, anchor_.z + (int)std::round(d.z));
      phase_ = Place; step_.reset();
      return;
    }
    switch (phase_) {
    case Place: {
      if (!step_.elapsed(rangeMs(m, "anchor-pearl-catch-place-delay"))) return;
      Swapper sw;
      if (hotbarFind(s.self, "respawn_anchor") < 0 && !holdingLike(s.self, "respawn_anchor")) { phase_ = Idle; return; }
      if (!sw.swapTo(g, s.self, "respawn_anchor") && !holdingLike(s.self, "respawn_anchor")) return; // switch pending: retry
      bool silent = m.bval("anchor-pearl-catch-rotate-silently");
      if (silent) { // aimed for the click only; the camera is put back right after
        float yaw, pitch; anglesTo(s.self.eye, Vec3(anchor_.x + .5f, anchor_.y + 1.f, anchor_.z + .5f), yaw, pitch);
        if (!silentFovOk(s, yaw, m.fval("anchor-pearl-catch-silent-aim-fov"))) return; // outside the Silent Aim FOV: retry next tick
        aimAction(yaw, pitch);
      }
      bool placedNow = placeAt(g, anchor_);
      if (silent) silentRestore(s);
      if (placedNow) {
        markOwnAnchor(anchor_);
        sw.finish(g, s.self, m.bval("anchor-pearl-catch-swap-back"));
        phase_ = m.bval("anchor-pearl-catch-safe-anchor") && airAt(g, cover_) ? Cover : Charge;
        step_.reset();
      } else phase_ = Idle;
      return;
    }
    case Cover: {
      if (!step_.elapsed(rangeMs(m, "anchor-pearl-catch-place-delay"))) return;
      const char* blk = m.enumVal("anchor-pearl-catch-safe-block") == "Obsidian" ? "obsidian" : "glowstone";
      Swapper sw;
      if (hotbarFind(s.self, blk) < 0 && !holdingLike(s.self, blk)) { phase_ = Charge; return; }
      if (!coverPlaceable(g, cover_, anchor_)) { phase_ = Charge; return; }
      if (!sw.swapTo(g, s.self, blk) && !holdingLike(s.self, blk)) return; // switch pending: retry
      placeAt(g, cover_);
      sw.finish(g, s.self, m.bval("anchor-pearl-catch-swap-back"));
      phase_ = Charge; step_.reset();
      return;
    }
    case Charge: {
      if (!step_.elapsed(rangeMs(m, "anchor-pearl-catch-charge-delay"))) return;
      { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; return; } }
      Swapper sw;
      if (hotbarFind(s.self, "glowstone") < 0 && !holdingLike(s.self, "glowstone")) { phase_ = Idle; return; }
      if (!sw.swapTo(g, s.self, "glowstone") && !holdingLike(s.self, "glowstone")) return; // switch pending: retry
      useOnTop(g, anchor_);
      sw.finish(g, s.self, m.bval("anchor-pearl-catch-swap-back"));
      boom_.reset();
      phase_ = Boom;
      return;
    }
    case Boom: {
      // wait for the pearl to land (entity gone) plus the detonate delay
      const EntityInfo* p = byHandle(s, pearl_);
      bool landed = !p || p->dead;
      if (!landed) return;
      if (!boom_.elapsed(rangeMs(m, "anchor-pearl-catch-detonate-delay"))) return;
      { int as = anchorState(g, anchor_); if (as < 0) return; /* not answered yet: retry */ if (!as) { phase_ = Idle; pearl_ = 0; return; } }
      float self = blastDamage(g, s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), kPowerAnchor, blastSelf(s));
      if (m.bval("anchor-pearl-catch-anti-suicide") && self >= s.self.health) return;
      if (m.bval("anchor-pearl-catch-damage-tick")) // whoever landed there cannot be hurt yet
        for (auto& e : s.entities)
          if (e.kind == EntKind::Player && !e.dead && e.hurtTime > 0 && isEnemyOf(s, e, false) && e.pos.distTo(landing_) < 3.f) return;
      if (!handForExplode(g, s, this)) return; // Swap Back off leaves the glowstone in hand
      useOnTop(g, anchor_);
      markExploded(anchor_);
      phase_ = Idle; pearl_ = 0;
      return;
    }
    default: break;
    }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("anchor-pearl-catch-render") || phase_ == Idle) return;
    Vec2 a;
    if (w2s(s, Vec3(anchor_.x + .5f, anchor_.y + .5f, anchor_.z + .5f), a))
      dl.rectOutline(Vec2(a.x - 10, a.y - 10), Vec2(a.x + 10, a.y + 10), m.cval("anchor-pearl-catch-anchor-color"), 1.5f, 3.f);
    if (phase_ >= Cover && cover_.x < 1e8f) {
      Vec2 c;
      if (w2s(s, Vec3(cover_.x + .5f, cover_.y + .5f, cover_.z + .5f), c))
        dl.rectOutline(Vec2(c.x - 8, c.y - 8), Vec2(c.x + 8, c.y + 8), m.cval("anchor-pearl-catch-safe-color"), 1.f, 2.f);
    }
    Vec2 l;
    if (w2s(s, landing_, l)) {
      dl.circle(l, 5.f, m.cval("anchor-pearl-catch-landing-color"), 24, 1.5f);
      dl.text(Vec2(l.x + 8, l.y - 6), "pearl", m.cval("anchor-pearl-catch-landing-color"), 13.f);
    }
  }
};
REGISTER_BEHAVIOR(AnchorPearlCatchB, "anchor-pearl-catch");
} // namespace

// ============================================================ Auto Crystal
namespace {
struct AutoCrystalB : Behavior {
  Timer step_;
  enum Phase { Idle, Place, Break } phase_ = Idle;
  Vec3 crystal_;
  bool switch_ = false; // Switch: crystals in hand once after enabling
  void onEnable(Module& m) override { phase_ = Idle; switch_ = m.bval("auto-crystal-switch"); }
  void onDisable(Module& m) override { // Always Break Last: the crystal under the crosshair still goes
    Game* g = client().game();
    if (!g || !m.bval("auto-crystal-always-break-last")) return;
    const GameSnapshot& s = client().snap();
    const EntityInfo* c = byHandle(s, g->crosshairEntity());
    if (s.inGame && c && c->kind == EntKind::Crystal && !c->dead) { g->attack(c->handle); registerAttack(c->handle); }
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (switch_) {
      int slot = hotbarFind(s.self, "end_crystal");
      if (slot >= 0 && !invq::hold(g, s.self, slot)) return; // switch pending
      if (slot >= 0) invq::keep();
      switch_ = false;
    }
    if (m.bval("auto-crystal-pause-on-kill")) {
      for (auto& e : s.entities)
        if (e.kind == EntKind::Player && e.dead && distTo(s, e) < 8.f) return;
    }
    const EntityInfo* t = playerTarget(s, 10.f);
    if (!t) { phase_ = Idle; return; }
    if (!m.bval("auto-crystal-in-air") && !s.self.onGround && phase_ == Idle) return;
    if (!step_.elapsed(rangeMs(m, "auto-crystal-delay"))) return;

    if (phase_ == Idle) {
      // existing crystal first
      for (auto* c : allOf(s, EntKind::Crystal, 6.f)) {
        (void)c; // crystal sits on top of its base block; hitting it needs no placement math
        phase_ = Break; step_.reset();
        return;
      }
      // place on obsidian adjacent to the target
      for (auto& c : ringCells(t->pos, 1)) {
        if (!airAt(g, c)) continue;
        if (!obbyAt(g, Vec3(c.x, c.y - 1, c.z))) continue;
        Swapper sw;
        if (!sw.swapTo(g, s.self, "end_crystal") && !holdingLike(s.self, "end_crystal")) return;
        if (m.bval("auto-crystal-head-bob")) {
          Vec3 ctr(c.x + .5f, c.y + .5f, c.z + .5f);
          float yaw, pitch; anglesTo(s.self.eye, ctr, yaw, pitch);
          rot::snap(s.self.yaw, pitch);
        }
        bool placed = placeAt(g, c);
        if (m.bval("auto-crystal-head-bob")) silentRestore(s); // your view stays
        if (placed) { crystal_ = c; phase_ = Break; step_.reset(); }
        return;
      }
      return;
    }
    // Break
    if (m.bval("auto-crystal-damage-tick") && t->hurtTime > 0) return;
    for (auto* c : allOf(s, EntKind::Crystal, 6.f)) {
      const bool bob = m.bval("auto-crystal-head-bob");
      if (bob) {
        float yaw, pitch; anglesTo(s.self.eye, aimPoint(s, *c, true), yaw, pitch);
        rot::snap(s.self.yaw, pitch);
      }
      g.attack(c->handle);
      registerAttack(c->handle);
      if (bob) silentRestore(s);
      phase_ = Idle; step_.reset();
      return;
    }
    phase_ = Idle;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("auto-crystal-render")) return;
    for (auto* c : allOf(s, EntKind::Crystal, 8.f)) {
      Box3 b = entBox(*c, 0.1f);
      drawBox3D(dl, s, b, m.cval("auto-crystal-color"), 1.2f);
    }
  }
};
REGISTER_BEHAVIOR(AutoCrystalB, "auto-crystal");
} // namespace

// ============================================================ Auto Hit Crystal
namespace {
// Reference AutoHitCrystal: a crosshair macro. Look at a block: obsidian is
// placed on it if it isn't obsidian already, a crystal goes on the obsidian, the
// crystal is hit -- once (Single Tap), twice (Double Tap) or forever (Infinite).
// Looking at a crystal hits it straight away. Every step waits Delay; the second
// tap waits Crystal Delay. Turns itself off when done (keybind module).
struct AutoHitCrystalB : Behavior {
  Timer step_, gap_;
  uint64_t stepMs_ = 0, gapMs_ = 0;
  int stage_ = 0;   // 0 decide, 1 obsidian, 2 crystal swap, 3/5 crystal place, 4/6 hit
  Timer stuck_;     // a stage that cannot progress ends the macro

  // first solid block along the look ray, and the face the ray entered through
  static bool lookBlock(Game& g, const GameSnapshot& s, Vec3& blk, int& face) {
    Vec3 dir = mcLookDir(s.self.yaw, s.self.pitch);
    Vec3 prev = blockCoord(s.self.eye);
    for (float t = 0.05f; t <= 4.5f; t += 0.05f) {
      Vec3 c = blockCoord(s.self.eye + dir * t);
      if (c.x == prev.x && c.y == prev.y && c.z == prev.z) continue;
      if (solidAt(g, c)) {
        Vec3 d = prev - c;
        face = d.y < 0 ? 0 : d.y > 0 ? 1 : d.z < 0 ? 2 : d.z > 0 ? 3 : d.x < 0 ? 4 : 5;
        blk = c;
        return true;
      }
      prev = c;
    }
    return false;
  }
  static float boxDist(const GameSnapshot& s, const EntityInfo& e) { // eye to the entity box
    float hw = e.size.x * .5f; const Vec3& p = s.self.eye;
    float dx = std::max({e.pos.x - hw - p.x, 0.f, p.x - (e.pos.x + hw)});
    float dy = std::max({e.pos.y - p.y, 0.f, p.y - (e.pos.y + e.size.y)});
    float dz = std::max({e.pos.z - hw - p.z, 0.f, p.z - (e.pos.z + hw)});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
  }
  static Vec3 faceOffset(int face) {
    static const float n[6][3] = { {0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0} };
    return Vec3(n[face][0], n[face][1], n[face][2]);
  }
  void next(Module& m) {
    stage_++;
    step_.reset(); stepMs_ = rangeMs(m, "auto-hit-crystal-delay");
    stuck_.reset();
  }
  void done(Module& m) { stage_ = 0; client().setModuleEnabled(&m, false); }
  bool lootNear(const GameSnapshot& s, const Vec3& at) { // Pause On Kill: a fresh drop pile
    int n = 0;
    for (auto& it : s.items) if (it.pos.distTo(at) <= 15.f && it.pos.y >= std::floor(at.y)) n++;
    return n > 3;
  }
  // the crystal to hit: under the crosshair, or (Silent Rotations) sitting on the
  // obsidian we look at, within 2.7 of our eye
  const EntityInfo* crystalToHit(Game& g, const GameSnapshot& s, bool allowSilent, bool& silent) {
    silent = false;
    if (uint64_t h = g.crosshairEntity())
      if (const EntityInfo* e = byHandle(s, h)) if (e->kind == EntKind::Crystal && !e->dead) return e;
    if (!allowSilent) return nullptr;
    Vec3 blk; int face;
    if (!lookBlock(g, s, blk, face) || !obbyAt(g, blk)) return nullptr;
    Vec3 top(blk.x + .5f, blk.y + 1.f, blk.z + .5f);
    for (auto& e : s.entities)
      if (e.kind == EntKind::Crystal && !e.dead && e.pos.distTo(top) < 1.f && boxDist(s, e) <= 2.7f) {
        silent = true;
        return &e;
      }
    return nullptr;
  }
  // hit a crystal; false = nothing hittable (yet)
  bool hit(Module& m, Game& g, const GameSnapshot& s, const EntityInfo* t) {
    if (m.bval("auto-hit-crystal-perfect-timing") && t && t->hurtTime != 0) return false;
    bool silent = false;
    const EntityInfo* c = crystalToHit(g, s, m.bval("auto-hit-crystal-silent-rotations"), silent);
    if (!c) return false;
    if (m.bval("auto-hit-crystal-pause-on-kill") && lootNear(s, c->pos)) return false;
    if (!atk::mayAttack(50)) return false;
    if (silent) {
      float yaw, pitch; anglesTo(s.self.eye, Vec3(c->pos.x, c->pos.y + 0.45f, c->pos.z), yaw, pitch);
      rot::snap(s.self.yaw, pitch); // reference: only the pitch is aimed
    }
    g.attack(c->handle);
    registerAttack(c->handle);
    if (silent) rot::snap(s.self.yaw, s.self.pitch);
    return true;
  }
  void onEnable(Module& m) override { stage_ = 0; step_.t0 = 0; stuck_.reset(); gapMs_ = rangeMs(m, "auto-hit-crystal-crystal-delay"); }
  void onDisable(Module&) override { stage_ = 0; }

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused() || s.onScreen) return;
    if (!step_.elapsed(stepMs_)) return;
    if (m.bval("auto-hit-crystal-stop-in-air") && !s.self.onGround) return;
    if (s.self.usingItem) return;
    if (stage_ > 0 && stuck_.elapsed(2500)) { done(m); return; } // could not finish
    const EntityInfo* t = playerTarget(s, 10.f);
    std::string mode = m.enumVal("auto-hit-crystal-crystal");
    bool multi = mode == "Double Tap" || mode == "Infinite";
    Vec3 blk; int face = 1;
    bool onBlock = lookBlock(g, s, blk, face);

    switch (stage_) {
    case 0: {
      if (m.bval("auto-hit-crystal-sword-only") && !contains(lower(s.self.heldName), "sword")) { done(m); return; }
      uint64_t h = g.crosshairEntity();
      const EntityInfo* ce = h ? byHandle(s, h) : nullptr;
      if (ce && ce->kind == EntKind::Crystal) { // already looking at a crystal: just hit it
        if (mode == "None") { done(m); return; }
        if (hit(m, g, s, t)) done(m);
        return;
      }
      if (!onBlock) { done(m); return; }
      if (obbyAt(g, blk)) { stage_ = 2; stuck_.reset(); return; }
      if (hotbarFind(s.self, "obsidian") < 0 && !holdingLike(s.self, "obsidian")) { done(m); return; }
      Swapper sw;
      if (!sw.swapTo(g, s.self, "obsidian") && !holdingLike(s.self, "obsidian")) return; // switch pending
      sw.keep();
      next(m); // -> 1
      return;
    }
    case 1: { // obsidian on the face we look at
      if (!onBlock) { done(m); return; }
      if (obbyAt(g, blk)) { next(m); return; }
      Vec3 into = blk + faceOffset(face);
      if (!airAt(g, into)) { done(m); return; }
      if (!holdingLike(s.self, "obsidian")) return; // the switch has not landed yet
      Vec3 hitP = Vec3(blk.x + .5f, blk.y + .5f, blk.z + .5f) + faceOffset(face) * 0.5f;
      g.useItemOn(hitP, blk, face);
      next(m); // -> 2 (the crosshair now rests on the new obsidian)
      return;
    }
    case 2: { // crystal in hand
      if (hotbarFind(s.self, "end_crystal") < 0 && !holdingLike(s.self, "end_crystal")) { done(m); return; }
      Swapper sw;
      if (!sw.swapTo(g, s.self, "end_crystal") && !holdingLike(s.self, "end_crystal")) return;
      sw.keep();
      next(m); // -> 3
      return;
    }
    case 3: case 5: { // crystal on the obsidian
      if (mode == "None") { done(m); return; }
      if (stage_ == 5 && !gap_.elapsed(gapMs_)) return;
      if (!onBlock || !obbyAt(g, blk)) return; // wait for the crosshair / the block to update
      if (!airAt(g, Vec3(blk.x, blk.y + 1.f, blk.z))) return;
      if (!holdingLike(s.self, "end_crystal")) return;
      g.useItemOn(Vec3(blk.x + .5f, blk.y + 1.f, blk.z + .5f), blk, 1);
      next(m); // -> 4 / 6
      return;
    }
    case 4: case 6: { // hit it
      if (stage_ == 6 && !gap_.elapsed(gapMs_)) return;
      if (!hit(m, g, s, t)) return;
      if (stage_ == 4 && multi) { stage_ = 5; gap_.reset(); gapMs_ = rangeMs(m, "auto-hit-crystal-crystal-delay"); stuck_.reset(); return; }
      if (stage_ == 6 && mode == "Infinite") { stage_ = 5; gap_.reset(); gapMs_ = rangeMs(m, "auto-hit-crystal-crystal-delay"); stuck_.reset(); return; }
      done(m);
      return;
    }
    }
  }
};
REGISTER_BEHAVIOR(AutoHitCrystalB, "auto-hit-crystal");
} // namespace

// ============================================================ Crystal Optimizer
namespace {
struct CrystalOptimizerB : Behavior {
  std::set<uint64_t> seen_;
  uint64_t hitAt_ = 0;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    (void)m;
    if (!s.inGame) return;
    // a crystal we hit is gone at once, not only when the server says so. One tick later: a
    // click of your own reaches the game after us
    const CombatShared& c = combat();
    if (c.attackAtMs != hitAt_ && nowMs() - c.attackAtMs >= 60) {
      hitAt_ = c.attackAtMs;
      const EntityInfo* e = nowMs() - hitAt_ < 500 ? byHandle(s, c.attackHandle) : nullptr;
      if (e && e->kind == EntKind::Crystal) g.removeEntity(e->handle);
    }
    if (seen_.size() > 512) seen_.clear();
    // attack each crystal the instant it appears -- no reaction delay at all
    for (auto& e : s.entities) {
      if (e.kind != EntKind::Crystal || e.dead) continue;
      if (!seen_.count(e.handle)) {
        seen_.insert(e.handle);
        if (distTo(s, e) <= 4.5f) {
          g.attack(e.handle);
          registerAttack(e.handle);
        }
      }
    }
  }
};
REGISTER_BEHAVIOR(CrystalOptimizerB, "crystal-optimizer");
} // namespace

// ============================================================ Auto Obby Crystal
namespace {
struct AutoObbyCrystalB : Behavior {
  enum Phase { Idle, PlaceObby, PlaceCrystal, Break } phase_ = Idle;
  Timer step_, first_;
  uint64_t target_ = 0;
  Vec3 obby_, crystal_;
  std::vector<Vec3> cands_;
  Vec3 startPos_; // where the target stood when this sequence began
  void abort(Module& m, const char* why) {
    phase_ = Idle;
    if (m.bval("auto-obby-crystal-debug-aborts")) client().notify(std::string("Auto Obby Crystal: ") + why);
  }
  static Vec3 capped(Vec3 v, float most) { float l = v.length(); return l > most ? v * (most / l) : v; }
  // the target's position a few ticks ahead (Predict Target)
  static Vec3 lead(Module& m, const GameSnapshot& s, const EntityInfo& t) {
    if (!m.bval("auto-obby-crystal-predict-target")) return t.pos;
    float ticks = m.fval("auto-obby-crystal-predict-ticks") + s.self.ping / 50.f * m.fval("auto-obby-crystal-predict-ping-bonus");
    return t.pos + capped((t.pos - t.prevPos) * ticks, m.fval("auto-obby-crystal-predict-max-offset"));
  }
  static Vec3 selfLead(Module& m, const GameSnapshot& s) {
    if (!m.bval("auto-obby-crystal-predict-self")) return s.self.pos;
    return s.self.pos + capped((s.self.pos - s.self.prevPos) * m.fval("auto-obby-crystal-self-predict-ticks"),
                               m.fval("auto-obby-crystal-self-predict-max-offset"));
  }
  // Path Lookahead: does the target walk into this cell within that many ticks?
  static bool inPath(const EntityInfo& t, const Vec3& c, int ticks) {
    Vec3 v = t.pos - t.prevPos;
    if (Vec3(v.x, 0, v.z).length() < 0.03f) return false;
    for (int i = 1; i <= ticks; i++) {
      Vec3 p = t.pos + v * (float)i;
      float hw = t.size.x * .5f;
      if (p.x + hw > c.x && p.x - hw < c.x + 1.f && p.z + hw > c.z && p.z - hw < c.z + 1.f && p.y + t.size.y > c.y && p.y < c.y + 1.f) return true;
    }
    return false;
  }
  // Momentum Mode: how well a blast at ctr pushes the target the wanted way, -1..1
  static float momentum(const std::string& mode, Game& g, const GameSnapshot& s, const EntityInfo& t, const Vec3& ctr) {
    if (mode == "None") return 0.f;
    Vec3 cell = blockCoord(t.pos), want;
    if (mode == "Away From Self") want = t.pos - s.self.pos;
    else if (mode == "Toward Center") want = Vec3(cell.x + .5f, 0, cell.z + .5f) - t.pos;
    else { // the closest one-block hole around them
      float best = 1e9f;
      for (int dx = -3; dx <= 3; dx++)
        for (int dz = -3; dz <= 3; dz++) {
          Vec3 h(cell.x + dx, cell.y - 1, cell.z + dz);
          if (!airAt(g, h) || !solidAt(g, h + Vec3(1, 0, 0)) || !solidAt(g, h + Vec3(-1, 0, 0)) ||
              !solidAt(g, h + Vec3(0, 0, 1)) || !solidAt(g, h + Vec3(0, 0, -1))) continue;
          Vec3 d(h.x + .5f - t.pos.x, 0, h.z + .5f - t.pos.z);
          if (d.length() < best) { best = d.length(); want = d; }
        }
    }
    want.y = 0;
    Vec3 push(t.pos.x - ctr.x, 0, t.pos.z - ctr.z);
    if (want.length() < 0.05f || push.length() < 0.05f) return 0.f;
    return want.normalized().dot(push.normalized());
  }
  bool hasTarget(Module& m, const GameSnapshot& s, const EntityInfo** out) {
    const EntityInfo* t = byHandle(s, target_);
    if (t && !t->dead && isEnemyOf(s, *t, false) && distTo(s, *t) <= m.fval("auto-obby-crystal-max-target-distance")) { *out = t; return true; }
    const EntityInfo* nt = playerTarget(s, std::min(m.fval("auto-obby-crystal-target-range"), m.fval("auto-obby-crystal-max-target-distance")));
    if (nt) { target_ = nt->handle; *out = nt; return true; }
    return false;
  }
  void onEnable(Module&) override { phase_ = Idle; target_ = 0; first_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    const EntityInfo* t = nullptr;
    if (!hasTarget(m, s, &t)) { if (phase_ != Idle) abort(m, "no target in range"); return; }
    // candidate search (also feeds the render pass)
    cands_.clear();
    float minDmg = m.fval("auto-obby-crystal-min-damage");
    float maxSelf = m.fval("auto-obby-crystal-max-self-damage");
    if (phase_ == Idle || phase_ == PlaceObby) {
      for (auto& c : ringCells(t->pos, 1)) {
        if (!airAt(g, c)) continue;
        bool existing = obbyAt(g, Vec3(c.x, c.y - 1, c.z));
        if (m.bval("auto-obby-crystal-only-existing-obby") && !existing) continue;
        PlaceTarget tmp;
        Vec3 below(c.x, c.y - 1, c.z);
        // the obsidian needs a free cell with a face to click; ordinary ground is neither
        if (!existing && (!airAt(g, below) || cellHasPlayer(s, below) || !placeVia(g, below, tmp))) continue;
        if (cellHasPlayer(s, c) || cellHasPlayer(s, Vec3(c.x, c.y + 1, c.z))) continue; // no room for the crystal
        Vec3 ctr(c.x + .5f, c.y + .5f, c.z + .5f);
        if (!existing && inPath(*t, below, (int)m.fval("auto-obby-crystal-path-lookahead"))) continue;
        if (!inUseReach(s, below)) continue;
        EntityInfo cr; // the crystal has to be hittable afterwards
        cr.pos = Vec3(c.x + .5f, c.y, c.z + .5f); cr.size = Vec2(2.f, 2.f);
        if (m.enumVal("auto-obby-crystal-break-mode") != "Manual" && AutoHitCrystalB::boxDist(s, cr) > m.fval("auto-obby-crystal-reach")) continue;
        Vec3 tp = lead(m, s, *t), sp = selfLead(m, s);
        float dmg = blastDamage(g, s, ctr, kPowerCrystal, blastTarget(*t, &tp));
        float self = blastDamage(g, s, ctr, kPowerCrystal, blastSelf(s, &sp));
        if (dmg < minDmg || self > maxSelf) continue;
        if (m.bval("auto-obby-crystal-anti-suicide") && self >= s.self.health + s.self.absorption) continue;
        cands_.push_back(c);
      }
    }
    switch (phase_) {
    case Idle: {
      if (!first_.elapsed(rangeMs(m, "auto-obby-crystal-first-action-delay"))) return;
      if (cands_.empty()) return;
      // score: damage - self, prefer-1x1 bonus (horizontally adjacent to feet)
      Vec3 best{}; float bestScore = -1e9f;
      for (auto& c : cands_) {
        Vec3 ctr(c.x + .5f, c.y + .5f, c.z + .5f);
        float score = blastDamage(g, s, ctr, kPowerCrystal, blastTarget(*t)) - blastDamage(g, s, ctr, kPowerCrystal, blastSelf(s));
        if (m.bval("auto-obby-crystal-prefer-1x1") &&
            std::abs(blockCoord(t->pos).x - c.x) + std::abs(blockCoord(t->pos).z - c.z) == 1) score += 2.f;
        if (m.bval("auto-obby-crystal-prefer-existing-obby") && obbyAt(g, Vec3(c.x, c.y - 1, c.z))) score += 1.f;
        score -= m.fval("auto-obby-crystal-yaw-change-weight") *
                 std::min(std::abs(wrapDegrees(anglesYaw(s, ctr) - s.self.yaw)), m.fval("auto-obby-crystal-yaw-change-cap"));
        score += m.fval("auto-obby-crystal-momentum-weight") * 2.f * momentum(m.enumVal("auto-obby-crystal-momentum-mode"), g, s, *t, ctr);
        if (score > bestScore) { bestScore = score; best = c; }
      }
      obby_ = Vec3(best.x, best.y - 1, best.z);
      crystal_ = best;
      startPos_ = t->pos;
      if (obbyAt(g, obby_)) { phase_ = PlaceCrystal; } // existing obby: skip straight to the crystal
      else if (m.bval("auto-obby-crystal-only-existing-obby")) return;
      else phase_ = PlaceObby;
      step_.reset();
      return;
    }
    case PlaceObby: {
      if (!step_.elapsed(rangeMs(m, "auto-obby-crystal-place-delay"))) return;
      // mid-sequence aborts: target ran
      if (t->pos.distTo(startPos_) > m.fval("auto-obby-crystal-mid-sequence-movement-tolerance")) { abort(m, "obsidian: target moved away"); return; }
      if (!airAt(g, obby_)) { phase_ = PlaceCrystal; return; }
      Swapper sw;
      if (hotbarFind(s.self, "obsidian") < 0 && !holdingLike(s.self, "obsidian")) { abort(m, "obsidian: none in the hotbar"); return; }
      if (!sw.swapTo(g, s.self, "obsidian") && !holdingLike(s.self, "obsidian")) return; // switch pending: retry
      if (!m.bval("auto-obby-crystal-fast-swap") && !holdingLike(s.self, "obsidian")) return; // place on the next tick
      bool silent = m.bval("auto-obby-crystal-rotate-silently");
      if (silent) { // aimed for the click only; the camera is put back right after
        float yaw, pitch; anglesTo(s.self.eye, Vec3(obby_.x + .5f, obby_.y + 1.f, obby_.z + .5f), yaw, pitch);
        if (!silentFovOk(s, yaw, m.fval("auto-obby-crystal-silent-aim-fov"))) return; // outside the Silent Aim FOV: retry next tick
        aimAction(yaw, pitch);
      }
      bool placedNow = placeAt(g, obby_);
      if (silent) silentRestore(s);
      if (placedNow) {
        sw.finish(g, s.self, m.bval("auto-obby-crystal-swap-back"));
        phase_ = PlaceCrystal; step_.reset();
      }
      return;
    }
    case PlaceCrystal: {
      if (!step_.elapsed(rangeMs(m, "auto-obby-crystal-place-delay"))) return;
      if (!obbyAt(g, obby_) || !airAt(g, crystal_)) { abort(m, "crystal: the spot is gone"); return; }
      if (t->pos.distTo(startPos_) > m.fval("auto-obby-crystal-mid-sequence-movement-tolerance")) { abort(m, "crystal: target moved away"); return; }
      Vec3 at(crystal_.x + .5f, crystal_.y + .5f, crystal_.z + .5f), tp = lead(m, s, *t);
      if (blastDamage(g, s, at, kPowerCrystal, blastTarget(*t, &tp)) < minDmg * m.fval("auto-obby-crystal-mid-sequence-damage-tolerance")) { abort(m, "crystal: too little damage now"); return; }
      Swapper sw;
      if (hotbarFind(s.self, "end_crystal") < 0 && !holdingLike(s.self, "end_crystal")) { abort(m, "crystal: none in the hotbar"); return; }
      if (!sw.swapTo(g, s.self, "end_crystal") && !holdingLike(s.self, "end_crystal")) return; // switch pending: retry
      if (!m.bval("auto-obby-crystal-fast-swap") && !holdingLike(s.self, "end_crystal")) return; // place on the next tick
      bool silent = m.bval("auto-obby-crystal-rotate-silently");
      if (silent) { // aimed for the click only; the camera is put back right after
        float yaw, pitch; anglesTo(s.self.eye, Vec3(obby_.x + .5f, obby_.y + 1.f, obby_.z + .5f), yaw, pitch);
        if (!silentFovOk(s, yaw, m.fval("auto-obby-crystal-silent-aim-fov"))) return; // outside the Silent Aim FOV: retry next tick
        aimAction(yaw, pitch);
      }
      PlaceTarget tgt;
      bool canPlace = placeVia(g, crystal_, tgt);
      if (canPlace) g.useItemOn(Vec3(obby_.x + .5f, obby_.y + 1.f, obby_.z + .5f), obby_, 1);
      if (silent) silentRestore(s);
      if (canPlace) { // crystal goes on the obsidian's top face
        sw.finish(g, s.self, m.bval("auto-obby-crystal-swap-back"));
        phase_ = Break; step_.reset();
      }
      return;
    }
    case Break: {
      std::string bm = m.enumVal("auto-obby-crystal-break-mode");
      if (bm == "Manual") return;
      if (!step_.elapsed(rangeMs(m, "auto-obby-crystal-break-delay"))) return;
      for (auto* c : allOf(s, EntKind::Crystal, 6.f)) {
        if (AutoHitCrystalB::boxDist(s, *c) > m.fval("auto-obby-crystal-reach")) continue;
        if (bm == "SwapAttack") {
          Swapper sw;
          if (!sw.swapTo(g, s.self, "sword") && !sw.swapTo(g, s.self, "axe")) break;
        }
        Vec3 p = aimPoint(s, *c, true);
        float yaw, pitch; anglesTo(s.self.eye, p, yaw, pitch);
        bool silent = m.bval("auto-obby-crystal-rotate-silently");
        if (silent && !silentFovOk(s, yaw, m.fval("auto-obby-crystal-silent-aim-fov"))) return; // outside the FOV
        if (silent) aimAction(yaw, pitch);
        g.attack(c->handle);
        registerAttack(c->handle);
        if (silent) silentRestore(s);
        phase_ = Idle; step_.reset();
        return;
      }
      // no crystal yet: keep waiting a break-delay cycle before re-searching
      if (step_.elapsed(rangeMs(m, "auto-obby-crystal-break-delay") * 4 + 200)) abort(m, "break: no crystal in reach");
      return;
    }
    }
  }
  float anglesYaw(const GameSnapshot& s, const Vec3& p) {
    float yaw, pitch; anglesTo(s.self.eye, p, yaw, pitch);
    return yaw;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("auto-obby-crystal-render")) return;
    if (m.bval("auto-obby-crystal-render-target")) {
      if (const EntityInfo* t = byHandle(s, target_))
        drawBox3D(dl, s, entBox(*t, 0.1f), m.cval("auto-obby-crystal-target-color"), 1.5f);
    }
    if (m.bval("auto-obby-crystal-render-placement") && phase_ >= PlaceObby) {
      Vec2 a;
      if (w2s(s, Vec3(obby_.x + .5f, obby_.y + .5f, obby_.z + .5f), a))
        dl.rectOutline(Vec2(a.x - 10, a.y - 10), Vec2(a.x + 10, a.y + 10), m.cval("auto-obby-crystal-obsidian-color"), 1.5f, 3.f);
      Vec2 c;
      if (w2s(s, Vec3(crystal_.x + .5f, crystal_.y + .5f, crystal_.z + .5f), c))
        dl.rectOutline(Vec2(c.x - 8, c.y - 8), Vec2(c.x + 8, c.y + 8), m.cval("auto-obby-crystal-crystal-color"), 1.f, 2.f);
    }
    if (m.bval("auto-obby-crystal-render-candidates")) {
      int n = 0, maxC = (int)m.fval("auto-obby-crystal-max-candidates");
      for (auto& c : cands_) {
        if (n++ >= maxC) break;
        Vec2 a;
        if (w2s(s, Vec3(c.x + .5f, c.y + .5f, c.z + .5f), a))
          dl.rectOutline(Vec2(a.x - 6, a.y - 6), Vec2(a.x + 6, a.y + 6), m.cval("auto-obby-crystal-candidate-color"), 1.f, 2.f);
      }
    }
  }
};
REGISTER_BEHAVIOR(AutoObbyCrystalB, "auto-obby-crystal");
} // namespace

// ============================================================ Cart family
namespace {
struct CartShared {
  std::set<uint64_t> placed; // TNT cart entity handles we placed
  std::vector<std::pair<Vec3, uint64_t>> recent; // rail cells placed recently, with timestamp
};
inline CartShared& carts() { static CartShared c; return c; }

// Place rail at `cell` then a TNT minecart on it.
inline bool placeRailCart(Game& g, const PlayerInfo& p, const Vec3& cell, int delayTicksIgnored = 0) {
  (void)delayTicksIgnored;
  Swapper rail;
  if (!rail.swapTo(g, p, "rail") && !holdingLike(p, "rail")) return false;
  if (!placeAt(g, cell)) return false;
  Swapper cart;
  if (!cart.swapTo(g, p, "tnt_minecart") && !holdingLike(p, "tnt_minecart")) return false;
  useOnTop(g, cell); // place the cart on the rail
  carts().recent.push_back({cell, nowMs()});
  return true;
}
// Claim minecart entities that appear on rails we just placed (auto-safe-cart
// uses this to tell our carts from enemy carts).
inline void trackPlacedCarts(const GameSnapshot& s) {
  for (auto& e : s.entities) {
    if (e.dead || !contains(lower(e.typeName), "minecart")) continue;
    Vec3 c = blockCoord(e.pos);
    for (size_t i = 0; i < carts().recent.size(); i++) {
      const Vec3& r = carts().recent[i].first;
      if (std::abs(c.x - r.x) <= 1.f && std::abs(c.z - r.z) <= 1.f && std::abs(c.y - r.y) <= 1.f) {
        carts().placed.insert(e.handle);
        carts().recent.erase(carts().recent.begin() + i);
        break;
      }
    }
  }
  uint64_t now = nowMs();
  carts().recent.erase(std::remove_if(carts().recent.begin(), carts().recent.end(),
                         [now](const std::pair<Vec3, uint64_t>& r) { return now - r.second > 10000; }),
                       carts().recent.end());
}

// One press, the whole cart: rail, TNT cart and a burning arrow onto it.
// Only a burning arrow sets off a TNT cart: Flame on the weapon, or a fire in front of the cart that the arrow flies through.
struct CartShot {
  struct Plan {
    std::string name;            // for messages
    int weapon = 0;              // 0 whatever works, 1 bow, 2 crossbow
    float charge = 6.f;          // bow, ticks
    bool arrowFirst = false;     // bow: rail and cart appear while the arrow is in the air
    uint64_t stepMs = 0;
    bool swapBack = true, safe = true;
  };
  enum Phase { Idle, Light, Rail, Seek, Draw, Fly, Settle };
  Vec3 cell;                     // where the cart goes

  bool busy() const { return phase_ != Idle; }
  Phase phase() const { return phase_; }

  bool start(Game& g, const GameSnapshot& s, const Plan& plan) {
    if (busy()) return false;
    plan_ = plan;
    if (!findCell(g, s)) return say("aim at a block within reach");
    if (!railThere(g) && hotbarFind(s.self, "rail") < 0) return say("no rail in the hotbar");
    if (hotbarFind(s.self, "tnt_minecart") < 0) return say("no TNT minecart in the hotbar");
    if (!pickWeapon(g, s)) return false;
    if (!crossbow_) {
      // the arrow has to reach the cart (through the fire): pull further back until it does
      float yaw, pitch;
      while (!solve(g, s, target(s), plan_.charge, true, yaw, pitch))
        if ((plan_.charge += 2.f) > 20.f) return say("the arrow cannot get there");
    } else if (fire_ && !crossesFire(s.self.eye - Vec3(0, .1f, 0), center())) return say("the arrow would miss the fire");
    // a TNT cart blows up with 4 plus up to 1.5 times the speed of the arrow: count on the worst
    const float f = plan_.charge / 20.f, worst = 4.f + 1.5f * (crossbow_ ? 3.15f : f * f + 2.f * f);
    if (plan_.safe && !contains(s.self.offhand.itemName, "totem_of_undying") &&
        blastDamage(g, s, center(), worst, blastSelf(s)) >= s.self.health + s.self.absorption) return say("too close, this could kill you");
    yaw_ = s.self.yaw; pitch_ = s.self.pitch;
    drawing_ = turned_ = false;
    to(fire_ && !contains(itemAt(g, fireCell_), "fire") ? Light : plan_.arrowFirst && !crossbow_ ? Draw : Rail);
    begun_ = 0;
    tick(g, s);
    return true;
  }

  void cancel(Game& g, const GameSnapshot& s) {
    if (!busy()) return;
    invq::release(g, s.self); // another slot first: that way the bow does not fire
    if (drawing_) g.setKey(keys::K_MOUSE_RIGHT, false);
    drawing_ = false;
    phase_ = Idle;
  }

  void tick(Game& g, const GameSnapshot& s) {
    if (!busy()) return;
    if (since_.elapsed(2500)) { say("took too long"); cancel(g, s); return; }
    switch (phase_) {
    case Light: {
      if (begun_++ && !since_.elapsed(plan_.stepMs)) return;
      Swapper lighter;
      if (!lighter.swapTo(g, s.self, "flint_and_steel")) return; // switch pending
      useOnTop(g, fireCell_ + Vec3(0, -1, 0));
      to(plan_.arrowFirst && !crossbow_ ? Draw : Rail);
      break;
    }
    case Rail: {
      if (!since_.elapsed(plan_.stepMs)) return;
      if (!railThere(g)) {
        Swapper rail;
        if (!rail.swapTo(g, s.self, "rail")) return;
        if (!placeAt(g, cell)) { say("no room for the rail"); cancel(g, s); return; }
        if (plan_.stepMs && !plan_.arrowFirst) { since_.reset(); return; } // the cart comes a step later
      }
      Swapper cart;
      if (!cart.swapTo(g, s.self, "tnt_minecart")) return;
      useOnTop(g, cell);
      carts().recent.push_back({ cell, nowMs() });
      to(plan_.arrowFirst && !crossbow_ ? Settle : Seek);
      break;
    }
    case Seek: // the cart is there once the server says so
      if (cartHere(s) && since_.elapsed(plan_.stepMs)) to(Draw);
      else if (since_.elapsed(800)) { say("the cart was not placed"); cancel(g, s); }
      break;
    case Draw:
      if (crossbow_) {
        if (!invq::hold(g, s.self, slot_, 600)) return;
        float yaw, pitch;
        anglesTo(s.self.eye, target(s), yaw, pitch);
        aimAction(yaw, pitch);
        g.useItem();
        silentRestore(s);
        to(Settle);
        return;
      }
      drawBow(g, s);
      break;
    case Fly: // the bow is let go in the next game tick: another slot before that would keep the arrow
      if (s.self.usingItem) return;
      turnBack(s);
      to(plan_.arrowFirst ? Rail : Settle);
      if (plan_.arrowFirst) { plan_.stepMs = 0; tick(g, s); } // no time to lose, the arrow is on its way
      break;
    case Settle:
      if (!since_.elapsed(100)) return;
      if (plan_.swapBack) invq::release(g, s.self); else invq::keep();
      phase_ = Idle;
      break;
    case Idle: break;
    }
  }

private:
  Plan plan_;
  Phase phase_ = Idle;
  Timer since_;
  Vec3 fireCell_;
  int slot_ = -1, begun_ = 0;
  bool crossbow_ = false, fire_ = false, drawing_ = false, turned_ = false;
  uint64_t drawnAt_ = 0;
  float yaw_ = 0, pitch_ = 0, aimYaw_ = 0, aimPitch_ = 0;

  bool say(const std::string& why) { client().notify(plan_.name + ": " + why, theme::ORANGE); return false; }
  void to(Phase p) { phase_ = p; since_.reset(); }
  Vec3 center() const { return cell + Vec3(.5f, .4f, .5f); }
  bool railThere(Game& g) const { return contains(itemAt(g, cell), "rail"); }

  bool findCell(Game& g, const GameSnapshot& s) {
    Vec3 none(0, -9999, 0);
    cell = none;
    const bool open = lookPlaceCell(g, s, cell);
    if (cell.y == none.y || (!open && !railThere(g))) return false;
    for (int i = 0; i < 3 && !solidAt(g, cell + Vec3(0, -1, 0)); i++) cell.y -= 1.f; // aimed at a wall: the floor below
    if (!solidAt(g, cell + Vec3(0, -1, 0)) || (!airAt(g, cell) && !railThere(g))) return false;
    return s.self.eye.distTo(cell + Vec3(.5f, 0, .5f)) <= 4.5f;
  }

  bool pickWeapon(Game& g, const GameSnapshot& s) {
    const PlayerInfo& p = s.self;
    int bow = -1, cross = -1;
    for (int i = 0; i < 9; i++) {
      const ItemStackInfo& it = p.hotbar[i];
      if (it.empty) continue;
      if (isId(it.itemName, "bow") && (bow < 0 || (it.flame && !p.hotbar[bow].flame))) bow = i;
      if (isId(it.itemName, "crossbow") && it.charged && cross < 0) cross = i;
    }
    const bool lighter = hotbarFind(p, "flint_and_steel") >= 0;
    auto arrows = [&] {
      auto arrow = [](const ItemStackInfo& it) { return !it.empty && contains(it.itemName, "arrow"); };
      return p.gameMode == 1 || arrow(p.offhand) || std::any_of(std::begin(p.hotbar), std::end(p.hotbar), arrow) || std::any_of(std::begin(p.mainInv), std::end(p.mainInv), arrow);
    };
    const bool haveBow = plan_.weapon != 2 && bow >= 0, haveCross = plan_.weapon != 1 && cross >= 0;
    if (!haveBow && !haveCross) return say(plan_.weapon == 2 ? "no loaded crossbow in the hotbar" : plan_.weapon == 1 ? "no bow in the hotbar" : "no bow or loaded crossbow in the hotbar");
    const bool useBow = haveBow && arrows();
    if (!useBow && !haveCross) return say("no arrows");
    // a loaded crossbow is the quickest, but it always needs the fire
    crossbow_ = haveCross && (lighter || !useBow);
    slot_ = crossbow_ ? cross : bow;
    fire_ = !p.hotbar[slot_].flame;
    if (!fire_) return true;
    Vec3 to(s.self.pos.x - (cell.x + .5f), 0, s.self.pos.z - (cell.z + .5f));
    fireCell_ = cell;
    if (std::abs(to.x) >= std::abs(to.z)) fireCell_.x += to.x > 0 ? 1.f : -1.f; else fireCell_.z += to.z > 0 ? 1.f : -1.f;
    if (contains(itemAt(g, fireCell_), "fire")) return true;
    if (!lighter) return say("needs a Flame bow, or flint and steel in the hotbar");
    if (cellHasPlayer(s, fireCell_)) return say("too close, no room for the fire");
    if (!airAt(g, fireCell_) || !solidAt(g, fireCell_ + Vec3(0, -1, 0))) return say("no room for the fire in front of it");
    return true;
  }

  const EntityInfo* cartHere(const GameSnapshot& s) const {
    for (auto& e : s.entities)
      if (!e.dead && e.kind != EntKind::Item && contains(e.typeName, "tnt_minecart") && blockCoord(e.pos + Vec3(0, .1f, 0)).distTo(cell) < 1.1f) return &e;
    return nullptr;
  }
  Vec3 target(const GameSnapshot& s) const {
    const EntityInfo* c = cartHere(s);
    return c ? c->pos + Vec3(0, .35f, 0) : center();
  }
  bool inFire(const Vec3& p) const { return blockCoord(p).distTo(fireCell_) < .5f; }
  bool crossesFire(const Vec3& a, const Vec3& b) const {
    for (int i = 0; i <= 40; i++) if (inFire(a + (b - a) * (i / 40.f))) return true;
    return false;
  }

  // the arrow's way: does it come through the fire and onto p, with nothing solid between?
  bool lands(Game* g, const Vec3& eye, float yaw, float pitch, float charge, const Vec3& p) const {
    const float f = std::min(1.f, charge / 20.f);
    Vec3 a = eye - Vec3(0, .1f, 0), v = mcLookDir(yaw, pitch) * (f * f + 2.f * f);
    bool lit = !fire_;
    for (int i = 0; i < 60; i++) {
      const float len = std::max(.01f, v.length());
      const int n = std::max(1, (int)std::ceil(len / .2f));
      for (int k = 0; k < n; k++) {
        const Vec3 q = a + v * ((float)k / n);
        lit = lit || inFire(q);
        if (std::abs(q.x - p.x) < .4f && std::abs(q.z - p.z) < .4f && std::abs(q.y - p.y) < .3f) return lit;
        if (g && solidAt(*g, blockCoord(q))) return false;
      }
      a = a + v; v = v * .99f; v.y -= .05f;
      if (a.y < p.y - 2.f) return false;
    }
    return false;
  }
  // The middle of the flat range of angles that hit. A high lob would miss: there one degree of
  // the bow's own spread already moves the landing by half a block.
  bool solve(Game& g, const GameSnapshot& s, const Vec3& p, float charge, bool blocks, float& yaw, float& pitch) const {
    float direct;
    anglesTo(s.self.eye, p, yaw, direct);
    float from = 0, last = 0;
    bool in = false;
    for (float a = std::min(89.f, direct + 4.f); a >= -88.f; a -= .5f) {
      const bool hit = lands(nullptr, s.self.eye, yaw, a, charge, p);
      if (hit && !in) from = a;
      if (hit) last = a;
      if (in && !hit) {
        const float mid = (from + last) * .5f;
        if (!blocks || lands(&g, s.self.eye, yaw, mid, charge, p)) { pitch = mid; return true; }
      }
      in = hit;
    }
    return false;
  }

  void drawBow(Game& g, const GameSnapshot& s) {
    if (!invq::hold(g, s.self, slot_, 2600)) return;
    if (!drawing_) { g.setKey(keys::K_MOUSE_RIGHT, true); drawing_ = true; drawnAt_ = 0; }
    float yaw, pitch;
    if (solve(g, s, target(s), plan_.charge, false, yaw, pitch)) { // you may have moved
      aimYaw_ = yaw; aimPitch_ = pitch; turned_ = true;
      rot::write(yaw, pitch, rot::Prio::Critical);
    }
    if (!s.self.usingItem) {
      if (since_.elapsed(700)) { say("the bow could not be drawn"); cancel(g, s); }
      return;
    }
    if (!drawnAt_) drawnAt_ = nowMs();
    const bool aimed = turned_ && std::abs(wrapDegrees(s.self.yaw - aimYaw_)) < 1.f && std::abs(s.self.pitch - aimPitch_) < 1.f;
    if (!aimed || nowMs() - drawnAt_ < (uint64_t)(plan_.charge * 50.f)) return;
    g.setKey(keys::K_MOUSE_RIGHT, false); // lets the arrow go
    drawing_ = false;
    to(Fly);
  }
  // your view goes back to where you looked, unless you moved it yourself
  void turnBack(const GameSnapshot& s) {
    if (turned_ && std::abs(wrapDegrees(s.self.yaw - aimYaw_)) < 1.f && std::abs(s.self.pitch - aimPitch_) < 1.f) rot::write(yaw_, pitch_, rot::Prio::Critical);
    turned_ = false;
  }
};

// Insta Cart: hold nothing, just press the key.
struct InstaCartB : Behavior {
  KeyEdge key_;
  CartShot shot_;
  void onDisable(Module&) override { if (Game* g = client().game()) shot_.cancel(*g, client().snap()); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) { shot_.cancel(g, s); return; }
    const int k = m.kval("insta-cart-trigger-key");
    if (k && key_.pressed(k)) {
      CartShot::Plan p;
      p.name = m.name;
      p.weapon = m.ival("insta-cart-weapon");
      p.arrowFirst = m.enumVal("insta-cart-order") == "Arrow first";
      p.charge = m.fval("insta-cart-bow-charge");
      p.stepMs = (uint64_t)(m.fval("insta-cart-switch-delay") * 50.f);
      p.swapBack = m.bval("insta-cart-swap-back");
      p.safe = m.bval("insta-cart-safe");
      shot_.start(g, s, p);
    } else shot_.tick(g, s);
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("insta-cart-render") || !shot_.busy()) return;
    Vec2 a;
    if (!w2s(s, shot_.cell + Vec3(.5f, .4f, .5f), a)) return;
    dl.rectOutline(Vec2(a.x - 10, a.y - 10), Vec2(a.x + 10, a.y + 10), theme::accent(), 1.5f, 0.f);
  }
};
REGISTER_BEHAVIOR(InstaCartB, "insta-cart");
} // namespace

namespace {
struct AutoCartB : Behavior {
  KeyEdge trigger_, overload_;
  CartShot shot_; // the trigger
  Timer step_, odelay_;
  int stage_ = 0; // 0 idle, 1 placed
  bool aimed_ = false; Vec3 aim_; // where the drawn bow would hit, for the highlight
  uint64_t bowBackAt_ = 0;
  uint64_t drawnAt_ = 0, want_ = 0; // bow drawn since, placing until
  Vec3 spot_;
  int stacked_ = 0;
  void onDisable(Module&) override { if (Game* g = client().game()) shot_.cancel(*g, client().snap()); }
  void onEnable(Module&) override { stage_ = 0; stacked_ = 0; drawnAt_ = want_ = bowBackAt_ = 0; aimed_ = false; }
  static float bowPower(float charge) { return charge * charge + charge * 2.f; } // blocks per tick
  // does an arrow shot like this pass through p?
  static bool arrowHits(const Vec3& eye, float yaw, float pitch, float power, const Vec3& p) {
    Vec3 a = eye - Vec3(0, .1f, 0), v = mcLookDir(yaw, pitch) * power;
    for (int i = 0; i < 60; i++) {
      Vec3 b = a + v, ab = b - a;
      float t = std::clamp((p - a).dot(ab) / std::max(1e-6f, ab.dot(ab)), 0.f, 1.f);
      if ((a + ab * t).distTo(p) < .45f) return true;
      a = b; v = v * .99f; v.y -= .05f;
    }
    return false;
  }
  // Auto Hit Placed: with the bow drawn, turn it onto the closest TNT cart (Silent Aim off) and let
  // go once it is charged and would hit. A bow shoots where you look, so Silent Aim cannot turn it.
  void hitPlaced(Module& m, Game& g, const GameSnapshot& s, float charge) {
    const EntityInfo* cart = findNamed(s, "tnt_minecart", m.fval("auto-cart-auto-hit-range"));
    if (!cart) return;
    const Vec3 at = cart->pos + Vec3(0, .35f, 0);
    if (rayBlocked(g, s.self.eye, at)) return;
    const float power = bowPower(charge);
    if (!m.bval("auto-cart-silent-aim")) {
      float yaw, pitch; anglesTo(s.self.eye, at, yaw, pitch);
      for (float up = 0.f; up <= 45.f; up += .5f)
        if (arrowHits(s.self.eye, yaw, pitch - up, power, at)) { rot::write(yaw, pitch - up, rot::Prio::Combat); break; }
    }
    if (charge * 20.f >= m.fval("auto-cart-auto-hit-min-charge") && arrowHits(s.self.eye, s.self.yaw, s.self.pitch, power, at))
      g.setKey(keys::K_MOUSE_RIGHT, false);
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) { shot_.cancel(g, s); return; }
    int tb = m.kval("auto-cart-trigger-bind");
    int ob = m.kval("auto-cart-overload-bind");
    bool trig = tb ? trigger_.pressed(tb) : false;
    bool hold = ob ? overload_.held(ob) : false;
    if (trig && !shot_.busy()) { // rail, cart and the shot; without a weapon for it the rail and the cart alone
      CartShot::Plan p;
      p.name = m.name;
      p.charge = std::max(4.f, m.fval("auto-cart-min-charge"));
      p.stepMs = (uint64_t)(m.fval("auto-cart-switch-delay") * 50.f);
      p.swapBack = m.bval("auto-cart-switch-back-to-bow");
      if (shot_.start(g, s, p)) { stage_ = 1; stacked_ = 1; spot_ = shot_.cell; step_.reset(); trig = false; }
    } else shot_.tick(g, s);
    if (shot_.busy()) { drawnAt_ = 0; aimed_ = false; return; }
    // the moment a drawn bow is let go: place where the arrow comes down (or on trigger)
    bool drawing = holdingBow(s) && s.self.usingItem;
    if (drawing && !drawnAt_) drawnAt_ = nowMs();
    float charge = drawnAt_ ? std::min(1.f, (nowMs() - drawnAt_) / 1000.f) : 0.f;
    bool shot = !drawing && drawnAt_ && holdingBow(s) && charge * 20.f >= m.fval("auto-cart-min-charge");
    aimed_ = false;
    if (drawing && m.enumVal("auto-cart-place-mode") == "Trajectory") {
      Vec3 land = simulateLanding(s.self.eye, mcLookDir(s.self.yaw, s.self.pitch) * bowPower(charge), 0.05f, 0.f, 100, &aimed_);
      aim_ = blockCoord(land + Vec3(0, .05f, 0));
    } else if (drawing) aimed_ = lookPlaceCell(g, s, aim_);
    if (drawing && m.bval("auto-cart-auto-hit-placed")) hitPlaced(m, g, s, charge);
    if (!drawing) drawnAt_ = 0;
    if (((shot && m.bval("auto-cart-on-bow-shot")) || trig || (hold && stage_ == 0)) && !want_) {
      bool ok = false;
      if (m.enumVal("auto-cart-place-mode") == "Trajectory" && shot) {
        Vec3 land = simulateLanding(s.self.eye, mcLookDir(s.self.yaw, s.self.pitch) * bowPower(charge), 0.05f, 0.f, 100, &ok);
        spot_ = blockCoord(land + Vec3(0, .05f, 0));
      } else ok = lookPlaceCell(g, s, spot_);
      // rails need a floor and an arm's length
      if (ok && s.self.eye.distTo(spot_ + Vec3(.5f, 0, .5f)) <= 4.5f && solidAt(g, spot_ + Vec3(0, -1, 0)) && !cellHasPlayer(s, spot_)) {
        want_ = nowMs() + 1000;
        step_.reset();
      }
    }
    if (want_) {
      if (nowMs() > want_ || !airAt(g, spot_)) want_ = 0;
      else if (placeRailCart(g, s.self, spot_, 0)) {
        // the shared hold remembers the pre-rail slot: release() puts the bow back
        if (!m.bval("auto-cart-switch-back-to-bow")) invq::keep();
        else bowBackAt_ = nowMs() + (uint64_t)(m.fval("auto-cart-bow-back-delay") * 50.f);
        stage_ = 1; stacked_ = 1; want_ = 0; step_.reset(); odelay_.reset();
      }
    }
    if (bowBackAt_ && nowMs() >= bowBackAt_) { invq::release(g, s.self); bowBackAt_ = 0; }
    // overload: more carts onto the same rail while the bind is held
    if (stage_ == 1 && !want_) {
      if (!contains(itemAt(g, spot_), "rail") || (!hold && step_.elapsed(3000))) stage_ = 0; // blown up, or done with it
      else if (hold && stacked_ < (int)m.fval("auto-cart-overload") && odelay_.elapsed(rangeMs(m, "auto-cart-overload-delay"))) {
        Swapper cart;
        if (cart.swapTo(g, s.self, "tnt_minecart") || holdingLike(s.self, "tnt_minecart")) {
          useOnTop(g, spot_);
          stacked_++;
          odelay_.reset();
          if (m.bval("auto-cart-switch-back-to-bow")) bowBackAt_ = nowMs();
        }
      }
    }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("auto-cart-render-path") || (stage_ != 1 && !aimed_)) return;
    Vec2 a;
    const Vec3& at = aimed_ ? aim_ : spot_;
    if (w2s(s, Vec3(at.x + .5f, at.y + .5f, at.z + .5f), a)) {
      dl.rectOutline(Vec2(a.x - 10, a.y - 10), Vec2(a.x + 10, a.y + 10), m.cval("auto-cart-render-color"), 1.5f, 3.f);
      dl.text(Vec2(a.x + 12, a.y - 8), "cart", m.cval("auto-cart-render-color"), 13.f);
    }
  }
};
REGISTER_BEHAVIOR(AutoCartB, "auto-cart");
} // namespace

namespace {
struct CartAuraB : Behavior {
  uint64_t target_ = 0, nextHit_ = 0;
  void onDisable(Module& m) override { if (Game* g = client().game()) sword_.finish(*g, client().snap().self, m.bval("cart-aura-swap-back")); stage_ = 0; target_ = 0; }
  Timer react_, swap_, back_;
  int stage_ = 0; // 0 idle, 1 swapped to sword, 2 hit
  Swapper sword_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    // nearest cart inside the FOV cone and in reach
    const float fov = m.fval("cart-aura-target-fov");
    const EntityInfo* cart = nullptr;
    float nd = std::max(reachLimit(), 3.f);
    for (auto& e : s.entities) {
      if (e.dead || e.kind == EntKind::Item || !contains(lower(e.typeName), "minecart")) continue;
      if (e.handle != target_ && fov < 360.f && s.camera().angleTo(e.pos) > fov * 0.5f) continue;
      float d = AutoHitCrystalB::boxDist(s, e);
      if (e.handle == target_) d = 0.f; // finish the one we started on
      if (AutoHitCrystalB::boxDist(s, e) <= std::max(reachLimit(), 3.f) && d <= nd) { nd = d; cart = &e; }
    }
    if (!cart) { // broken or gone: back to your slot
      if (stage_ && back_.elapsed((uint64_t)m.fval("cart-aura-swap-back-delay"))) {
        sword_.finish(g, s.self, m.bval("cart-aura-swap-back"));
        stage_ = 0;
      }
      target_ = 0;
      return;
    }
    if (target_ != cart->handle) { target_ = cart->handle; react_.reset(); reactMs_ = rangeMs(m, "cart-aura-reaction-delay"); if (stage_ == 2) stage_ = 1; }
    // aim starts immediately, only the attack waits for the reaction delay
    Vec3 p = aimPoint(s, *cart, true);
    if (m.bval("cart-aura-humanized-aim")) {
      float d = s.self.eye.distTo(cart->pos);
      p = p + Vec3(rng().next01() - .5f, rng().next01() - .5f, rng().next01() - .5f) * (0.08f + 0.12f / std::max(1.f, d));
    }
    float yaw, pitch; anglesTo(s.self.eye, p, yaw, pitch);
    rot::write(yaw, pitch, rot::Prio::Combat); // continuous lock; the manager arbitrates
    if (!react_.elapsed(reactMs_)) return;
    if (stage_ == 0) {
      if (hotbarFind(s.self, "sword") >= 0 && !holdingLike(s.self, "sword") && !sword_.swapTo(g, s.self, "sword", 3600000)) return; // switch pending
      stage_ = 1; swap_.reset(); nextHit_ = 0;
      return;
    }
    // stay on the sword until the cart is broken: swapping back after every hit left each one too weak
    if (!swap_.elapsed((uint64_t)m.fval("cart-aura-swap-delay")) || nowMs() < nextHit_ || !atk::mayAttack(50)) return;
    g.attack(cart->handle);
    registerAttack(cart->handle);
    nextHit_ = nowMs() + rangeMs(m, "cart-aura-attack-delay");
    stage_ = 2; back_.reset();
  }
  uint64_t reactMs_ = 0;
};
REGISTER_BEHAVIOR(CartAuraB, "cart-aura");
} // namespace

namespace {
struct CartPearlCatchB : Behavior {
  enum Phase { Idle, Place, Ignite, Fire, Draw } phase_ = Idle;
  bool drawing_ = false; // we hold the use key
  void onDisable(Module&) override { if (Game* g = client().game(); g && drawing_) g->setKey(keys::K_MOUSE_RIGHT, false); drawing_ = false; phase_ = Idle; }
  Timer step_; uint64_t pearl_ = 0; Vec3 landing_, spot_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (phase_ == Idle) {
      for (auto& e : s.entities) {
        if (!enemyPearl(s, e) || distTo(s, e) > m.fval("cart-pearl-catch-scan-range")) continue;
        Vec3 v = e.pos - e.prevPos;
        bool hit = false;
        Vec3 land = simulateLanding(e.pos, v, 0.03f, 0.f, 120, &hit);
        if (!hit) continue;
        // (TNT cart at the landing spot: only our own damage matters here)
        float self = blastDamage(g, s, land, 4.f, blastSelf(s));
        if (self > m.fval("cart-pearl-catch-max-self-damage")) continue;
        if (blastDamage(g, s, land, 4.f, blastPoint(land)) < m.fval("cart-pearl-catch-min-damage")) continue;
        pearl_ = e.handle; landing_ = land; spot_ = blockCoord(land + Vec3(0, .05f, 0));
        if (!airAt(g, spot_) || !inUseReach(s, spot_)) continue;
        phase_ = Place; step_.reset();
        break;
      }
      return;
    }
    if (phase_ == Place) {
      if (!step_.elapsed((uint64_t)(m.fval("cart-pearl-catch-switch-delay") * 50.f))) return;
      const EntityInfo* p = byHandle(s, pearl_);
      if (p && !p->dead) return; // wait for the landing
      if (!airAt(g, spot_)) { phase_ = Idle; return; }
      if (!placeRailCart(g, s.self, spot_, (int)m.fval("cart-pearl-catch-switch-delay"))) { phase_ = Idle; return; }
      phase_ = Ignite; step_.reset();
      return;
    }
    const bool xbow = m.bval("cart-pearl-catch-prefer-xbow") && hotbarFind(s.self, "crossbow") >= 0 && hotbarFind(s.self, "flint_and_steel") >= 0;
    int bow = -1;
    for (int i = 0; i < 9; i++) if (isId(s.self.hotbar[i].itemName, "bow")) bow = i;
    if (phase_ != Draw && !step_.elapsed((uint64_t)(m.fval("cart-pearl-catch-switch-delay") * 50.f))) return;
    if (phase_ == Ignite) { // the arrow only sets the cart off when it burns: a fire on our side of the rail
      Vec3 d = s.self.pos - Vec3(spot_.x + .5f, s.self.pos.y, spot_.z + .5f), f = spot_;
      if (std::abs(d.x) >= std::abs(d.z)) f.x += d.x > 0 ? 1.f : -1.f; else f.z += d.z > 0 ? 1.f : -1.f;
      if (hotbarFind(s.self, "flint_and_steel") >= 0 && airAt(g, f) && solidAt(g, f + Vec3(0, -1, 0)) && !cellHasPlayer(s, f)) {
        Swapper fs;
        if (!fs.swapTo(g, s.self, "flint_and_steel")) return; // switch pending
        useOnTop(g, f + Vec3(0, -1, 0));
      }
      phase_ = Fire; step_.reset();
      return;
    }
    const EntityInfo* cart = findNamed(s, "minecart", 6.f);
    if (!cart || (!xbow && bow < 0)) { stop(g, s); return; }
    float yaw, pitch; anglesTo(s.self.eye, cart->pos + Vec3(0, .35f, 0), yaw, pitch);
    bool silent = m.bval("cart-pearl-catch-silent-aim");
    if (silent && !silentFovOk(s, yaw, m.fval("cart-pearl-catch-silent-aim-fov"))) return; // outside the Silent Aim FOV: not this tick
    if (xbow) {
      Swapper cb;
      if (!cb.swapTo(g, s.self, "crossbow")) return; // switch pending
      aimAction(yaw, pitch);
      g.useItem(); // fire the charged crossbow
      if (silent) silentRestore(s); // silent: the camera never moved
      stop(g, s);
      return;
    }
    // a bow shoots where you look when it is let go: that needs a real turn
    if (!invq::hold(g, s.self, bow, 2000)) return;
    rot::write(yaw, pitch, rot::Prio::Combat);
    if (phase_ == Fire) { g.setKey(keys::K_MOUSE_RIGHT, true); drawing_ = true; phase_ = Draw; step_.reset(); return; }
    if (step_.elapsed(700)) stop(g, s);
  }
  void stop(Game& g, const GameSnapshot& s) {
    if (drawing_) g.setKey(keys::K_MOUSE_RIGHT, false); // lets the arrow go; the held slot goes back on its own
    else invq::release(g, s.self);
    drawing_ = false; phase_ = Idle; pearl_ = 0;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("cart-pearl-catch-render") || phase_ == Idle) return;
    Vec2 a;
    if (w2s(s, Vec3(spot_.x + .5f, spot_.y + .5f, spot_.z + .5f), a))
      dl.text(a, "TNT", 0xFFFF5555, 14.f);
  }
};
REGISTER_BEHAVIOR(CartPearlCatchB, "cart-pearl-catch");
} // namespace

namespace {
struct CartRefillB : Behavior {
  KeyEdge key_;
  Timer delay_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || !snapOpen(s)) return;
    int slot = (int)m.fval("cart-refill-target-slot") - 1;
    if (slot < 0 || slot > 8) return;
    bool go = m.enumVal("cart-refill-mode") == "Always" ||
             (m.enumVal("cart-refill-mode") == "Keybind" && key_.held(m.kval("cart-refill-refill-key")));
    if (!go) return;
    const ItemStackInfo& hot = s.self.hotbar[slot];
    bool need = !contains(lower(hot.itemName), "tnt_minecart"); // carts do not stack
    if (!need) return;
    if (!delay_.elapsed((uint64_t)m.fval("cart-refill-delay"))) return;
    int src = invFind(s.self, "tnt_minecart");
    if (src < 0) return;
    g.clickSlot(mainMenuSlot(s, src - 9), slot, "SWAP");
    delay_.reset();
  }
  bool snapOpen(const GameSnapshot& s) { return s.onScreen; }
};
REGISTER_BEHAVIOR(CartRefillB, "cart-refill");
} // namespace

namespace {
struct CartStealerB : Behavior {
  KeyEdge key_;
  Timer delay_;
  bool pulled_ = false;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || !s.onScreen) { pulled_ = false; return; }
    int bind = m.kval("cart-stealer-activate-key");
    if (bind && !key_.held(bind)) return;
    // container menu slots (shulker): pull every minecart stack out
    // (the menu ends with the player's own 36 slots)
    int n = (int)s.containerSlots.size() - 36, cart = -1;
    if (n <= 0) return;
    for (int i = 0; i < n && cart < 0; i++)
      if (!s.containerSlots[i].empty && contains(lower(s.containerSlots[i].itemName), "minecart")) cart = i;
    if (cart >= 0) {
      if (!delay_.elapsed(rangeMs(m, "cart-stealer-delay"))) return;
      g.clickSlot(cart, 0, "QUICK_MOVE"); // one pull per delay window
      delay_.reset();
      pulled_ = true;
    } else if (pulled_) {
      pulled_ = false;
      if (m.bval("cart-stealer-close")) g.closeScreen();
    }
  }
};
REGISTER_BEHAVIOR(CartStealerB, "cart-stealer");
} // namespace

namespace {
struct XbowCartB : Behavior {
  Timer step_;
  enum Phase { Idle, Place, Ignite, Fire } phase_ = Idle;
  Vec3 spot_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (phase_ == Idle) {
      if (!holdingLike(s.self, "crossbow")) return;
      Vec3 look = mcLookDir(s.self.yaw, s.self.pitch);
      Vec3 cell = blockCoord(s.self.eye + look * 4.f);
      if (!airAt(g, cell)) return;
      spot_ = cell; phase_ = Place; step_.reset();
      return;
    }
    if (phase_ == Place) {
      if (!step_.elapsed((uint64_t)(m.fval("xbow-cart-switch-delay") * 50.f))) return;
      if (!airAt(g, spot_)) { phase_ = Ignite; return; }
      if (placeRailCart(g, s.self, spot_, (int)m.fval("xbow-cart-switch-delay"))) {
        phase_ = Ignite; step_.reset();
      }
      return;
    }
    if (phase_ == Ignite) { // reference SWITCH_FIRE: fire on the block between us and the cart
      if (!step_.elapsed((uint64_t)(m.fval("xbow-cart-switch-delay") * 50.f))) return;
      Vec3 fire;
      if (hotbarFind(s.self, "flint_and_steel") < 0 || !fireCell(g, s, fire)) { phase_ = Fire; step_.reset(); return; } // shoot anyway
      Swapper fs;
      if (!fs.swapTo(g, s.self, "flint_and_steel") && !holdingLike(s.self, "flint_and_steel")) return; // switch pending
      useOnTop(g, Vec3(fire.x, fire.y - 1.f, fire.z)); // lights the cell above the clicked block
      phase_ = Fire; step_.reset();
      return;
    }
    if (!step_.elapsed((uint64_t)(m.fval("xbow-cart-switch-delay") * 50.f))) return;
    const EntityInfo* cart = findNamed(s, "minecart", 6.f);
    if (!cart) { finish(m); return; }
    Vec3 p = aimPoint(s, *cart, true);
    float yaw, pitch; anglesTo(s.self.eye, p, yaw, pitch);
    bool silent = m.bval("xbow-cart-silent-aim");
    if (silent && !silentFovOk(s, yaw, m.fval("xbow-cart-silent-aim-fov"))) return; // outside the Silent Aim FOV: not this tick
    aimAction(yaw, pitch);
    invq::release(g, s.self); // placeRailCart left the cart in hand: crossbow back first
    g.useItem(); // fire the charged crossbow
    if (silent) silentRestore(s); // silent: the camera never moved
    finish(m);
  }
  // the arrow must fly through fire to detonate the TNT cart: the free cell next to
  // the rail on our side (solid ground under it), else any free side of the rail
  bool fireCell(Game& g, const GameSnapshot& s, Vec3& out) {
    Vec3 d = s.self.pos - Vec3(spot_.x + .5f, s.self.pos.y, spot_.z + .5f);
    int sx = std::abs(d.x) >= std::abs(d.z) ? (d.x > 0 ? 1 : -1) : 0;
    int sz = sx == 0 ? (d.z > 0 ? 1 : -1) : 0;
    const int cand[5][2] = { {sx, sz}, {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    for (auto& c : cand) {
      Vec3 f(spot_.x + c[0], spot_.y, spot_.z + c[1]);
      if (airAt(g, f) && solidAt(g, Vec3(f.x, f.y - 1.f, f.z))) { out = f; return true; }
    }
    return false;
  }
  // one-shot: each bind press runs one rail -> cart -> fire sequence
  void finish(Module& m) { phase_ = Idle; client().setModuleEnabled(&m, false); }
  void onDisable(Module&) override { phase_ = Idle; }
};
REGISTER_BEHAVIOR(XbowCartB, "xbow-cart");
} // namespace

namespace {
struct AutoSafeCartB : Behavior {
  Timer step_;
  std::map<uint64_t, int> covered_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    trackPlacedCarts(s);
    if (!step_.elapsed(rangeMs(m, "auto-safe-cart-delay"))) return;
    float range = m.fval("auto-safe-cart-range");
    for (auto& e : s.entities) {
      if (e.dead || !contains(lower(e.typeName), "minecart")) continue;
      if (s.self.pos.distTo(e.pos) > range) continue;
      bool own = carts().placed.count(e.handle) > 0;
      std::string protect = m.enumVal("auto-safe-cart-protect");
      if (protect == "Only Self" && !own) continue;
      if (protect == "Only Enemy" && own) continue;
      float dmg = blastDamage(g, s, e.pos, tntCartPower(e), blastSelf(s));
      if (dmg < m.fval("auto-safe-cart-min-damage")) continue;
      if (dmg <= m.fval("auto-safe-cart-max-damage")) continue;
      if (!covered_.count(e.handle)) { covered_[e.handle] = 0; step_.reset(); return; } // first seen: wait Delay once
      int placed = covered_[e.handle];
      if (placed >= (int)m.fval("auto-safe-cart-max-blocks")) continue;
      // cover the cell between the cart and us
      Vec3 cartC = blockCoord(e.pos), selfC = blockCoord(s.self.pos);
      Vec3 d = Vec3(selfC.x - cartC.x, 0, selfC.z - cartC.z);
      if (d.length() > 0.01f) d = d.normalized();
      Vec3 cell(cartC.x + (int)std::round(d.x), cartC.y, cartC.z + (int)std::round(d.z));
      if (!airAt(g, cell) || cellHasPlayer(s, cell)) cell = Vec3(cartC.x, cartC.y + 1, cartC.z);
      if (!airAt(g, cell)) { covered_[e.handle] = (int)m.fval("auto-safe-cart-max-blocks"); continue; }
      if (m.enumVal("auto-safe-cart-mode") == "Legit") { // only the spot you look at
        Vec3 look;
        if (!lookPlaceCell(g, s, look) || look.x != cell.x || look.y != cell.y || look.z != cell.z) continue;
      }
      float yaw, pitch; anglesTo(s.self.eye, cell + Vec3(.5f, .5f, .5f), yaw, pitch);
      if (!silentFovOk(s, yaw, m.fval("auto-safe-cart-fov"))) continue;
      const std::string swap = m.enumVal("auto-safe-cart-swap");
      const char* wants[4] = {
        m.bval("auto-safe-cart-blocks-logs") ? "log" : nullptr,
        m.bval("auto-safe-cart-blocks-planks") ? "planks" : nullptr,
        m.bval("auto-safe-cart-blocks-cobblestone") ? "cobblestone" : nullptr,
        m.bval("auto-safe-cart-blocks-obsidian") ? "obsidian" : nullptr,
      };
      Swapper sw;
      bool ok = false;
      for (auto* w : wants) {
        if (!w) continue;
        if (holdingLike(s.self, w) || (swap != "None" && sw.swapTo(g, s.self, w))) { ok = true; break; }
      }
      if (!ok) continue;
      if (placeAt(g, cell)) {
        covered_[e.handle] = placed + 1;
        step_.reset();
      }
      if (swap == "Silent") sw.back(g, s.self); // same tick
      return;
    }
    // prune dead carts
    for (auto it = covered_.begin(); it != covered_.end();) {
      if (!byHandle(s, it->first)) it = covered_.erase(it);
      else ++it;
    }
  }
};
REGISTER_BEHAVIOR(AutoSafeCartB, "auto-safe-cart");
} // namespace

// ============================================================ Cobweb Placer
namespace {
struct CobwebPlacerB : Behavior {
  int pulled_ = -1, pulledHot_ = -1; // inventory slot we pulled a web from (to put it back)
  Timer delay_;
  uint64_t lastTarget_ = 0;
  int webs_ = 0;
  bool wasFalling_ = false;
  void onEnable(Module&) override { webs_ = 0; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!delay_.elapsed(rangeMs(m, "cobweb-placer-delay"))) return;
    Vec3 cell(0, 1e9f, 0);
    std::string mode = m.enumVal("cobweb-placer-mode");
    if (mode == "Manual") {
      if (!lookPlaceCell(g, s, cell)) return; // the free cell in front of the block you look at
    } else {
      const EntityInfo* t = playerTarget(s, m.fval("cobweb-placer-target-range"));
      if (!t) { webs_ = 0; return; }
      if (t->handle != lastTarget_) { lastTarget_ = t->handle; webs_ = 0; }
      if (m.bval("cobweb-placer-only-when-falling")) {
        // walk the trajectory until it hits ground; web the landing block
        if (t->onGround) { wasFalling_ = false; return; }
        wasFalling_ = true;
        Vec3 v = t->pos - t->prevPos;
        bool hit = false;
        Vec3 land = simulateLanding(t->pos, v, 0.08f, 0.f, 100, &hit, /*living*/ true);
        if (!hit) return;
        cell = blockCoord(land);
      } else {
        Vec3 v = t->pos - t->prevPos;
        cell = blockCoord(t->pos + v * m.fval("cobweb-placer-lead-ticks"));
      }
      if (webs_ >= (int)m.fval("cobweb-placer-max-webs-per-fall")) return;
    }
    if (cell.y > 1e8f) return;
    // Head Trap: when the feet block is taken, the head-level block is the next candidate
    if (!airAt(g, cell)) {
      Vec3 head(cell.x, cell.y + 1.f, cell.z);
      if (!(m.bval("cobweb-placer-head-trap") && airAt(g, head))) return;
      cell = head;
    }
    if (clickq::pending()) return; // our inventory pull is still queued: place once it lands
    Swapper sw;
    bool have = holdingLike(s.self, "cobweb");
    if (!have && m.enumVal("cobweb-placer-swap") == "Swap") have = sw.swapTo(g, s.self, "cobweb");
    if (!have && m.bval("cobweb-placer-from-inventory")) {
      // pull one from the main inventory into the held slot through the click
      // queue; it goes out on the next safe tick and we place on a later tick
      int inv = invFind(s.self, "cobweb");
      if (inv >= 0) { clickq::submit(g, s, inv, s.self.hotbarIndex, "SWAP"); pulled_ = inv; pulledHot_ = s.self.hotbarIndex; }
      return;
    }
    if (!have) return;
    if (placeAt(g, cell)) {
      webs_++;
      delay_.reset();
      if (pulled_ >= 0) { // put the inventory stack back where it came from (queued too)
        clickq::submit(g, s, pulled_, pulledHot_, "SWAP");
        pulled_ = -1;
      } else if (m.bval("cobweb-placer-silent")) {
        sw.back(g, s.self); // silent: back the same tick, the swap is never seen
      } else if (sw.prevSlot >= 0) {
        // Switch Back right after placing: the configured Slot or the Original one
        if (m.enumVal("cobweb-placer-switch-back") == "Original") sw.back(g, s.self);
        else { sw.keep(); if (invq::hold(g, s.self, (int)m.fval("cobweb-placer-switch-slot") - 1)) invq::keep(); }
      } else {
        // Auto Switch Back (the web was already in hand): Off keeps it; Slot / Original
        std::string back = m.enumVal("cobweb-placer-auto-switch-back");
        if (back == "Original") sw.back(g, s.self);
        else {
          sw.keep();
          if (back == "Slot" && invq::hold(g, s.self, (int)m.fval("cobweb-placer-auto-switch-slot") - 1)) invq::keep();
        }
      }
      // Manual is a one-shot (a bind press drops one web at the crosshair);
      // Auto keeps watching for targets until you turn it off
      if (mode == "Manual") client().setModuleEnabled(&m, false);
    }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("cobweb-placer-render")) return;
    const EntityInfo* t = playerTarget(s, m.fval("cobweb-placer-target-range"));
    if (!t) return;
    Vec3 v = t->pos - t->prevPos;
    Vec3 cell = blockCoord(t->pos + v * m.fval("cobweb-placer-lead-ticks"));
    Vec2 a;
    if (w2s(s, Vec3(cell.x + .5f, cell.y + .5f, cell.z + .5f), a))
      dl.rectOutline(Vec2(a.x - 8, a.y - 8), Vec2(a.x + 8, a.y + 8), m.cval("cobweb-placer-render-color"), 1.f, 2.f);
  }
};
REGISTER_BEHAVIOR(CobwebPlacerB, "cobweb-placer");
} // namespace

// ============================================================ Anti Web
namespace {
struct AntiWebB : Behavior {
  Timer step_;
  bool scoop_ = false;
  Swapper sw_;
  uint64_t giveUpAt_ = 0, scoopAt_ = 0;
  static bool inWeb(Module& m, Game& g, const GameSnapshot& s) {
    float hw = m.bval("anti-web-partial-webs") ? 0.3f : 0.f;
    for (float dx : { -hw, hw }) for (float dz : { -hw, hw }) for (float dy : { 0.f, 1.f })
      if (isId(itemAt(g, blockCoord(s.self.pos + Vec3(dx, dy, dz))), "cobweb")) return true;
    return false;
  }
  void done(Module& m, Game& g, const GameSnapshot& s) { scoop_ = false; sw_.finish(g, s.self, m.bval("anti-web-swap-back")); }
  void onDisable(Module&) override { if (Game* g = client().game(); g && scoop_) sw_.back(*g, client().snap().self); scoop_ = false; }
  // A bucket ignores the clicked block and aims along the player's rotation.
  void bucket(Game& g, const GameSnapshot& s, bool legit, const Vec3* at = nullptr) {
    if (legit) { g.useItem(); return; }
    float yaw = s.self.yaw, pitch = 89.9f;
    if (at) anglesTo(s.self.eye, *at + Vec3(.5f, .5f, .5f), yaw, pitch);
    aimAction(yaw, pitch);
    g.useItem();
    silentRestore(s);
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "anti-web-delay"))) return;
    bool legit = m.enumVal("anti-web-mode") == "Legit";
    if (scoop_) { // the water has washed the web away: take it back
      if (nowMs() > giveUpAt_ || !isId(s.self.heldName, "bucket")) { done(m, g, s); return; }
      if (nowMs() < scoopAt_ && inWeb(m, g, s)) return; // water moves one block every 5 ticks: wait until the web is gone
      // our source: with a web at head height it lands beside or above us, not at our feet
      const Vec3 me = blockCoord(s.self.pos);
      Vec3 src;
      float best = 1e9f;
      for (int y = 3; y >= -1; y--) for (int x = -2; x <= 2; x++) for (int z = -2; z <= 2; z++) {
        Vec3 c = me + Vec3((float)x, (float)y, (float)z);
        float d = s.self.eye.distTo(c + Vec3(.5f, .5f, .5f));
        if (d < best && liquids::sourceAt(g, (int)c.x, (int)c.y, (int)c.z) == liquids::Water && liquids::ownAge(g, (int)c.x, (int)c.y, (int)c.z) >= 0) { best = d; src = c; }
      }
      bucket(g, s, legit, best < 1e8f ? &src : nullptr);
      step_.reset();
      return;
    }
    if (!inWeb(m, g, s)) return;
    if (legit && !isId(lookedAtBlock(g, s), "cobweb")) return; // you aim, it clicks
    if (m.enumVal("anti-web-swap") == "Normal") {
      if (hotbarFind(s.self, "water_bucket") < 0 || !sw_.swapTo(g, s.self, "water_bucket", 3000)) return;
    } else if (!holdingLike(s.self, "water_bucket")) return;
    bucket(g, s, legit);
    scoop_ = true;
    giveUpAt_ = nowMs() + 2000;
    scoopAt_ = nowMs() + 900;
    step_.reset();
  }
};
REGISTER_BEHAVIOR(AntiWebB, "anti-web");
} // namespace

// ============================================================ Ghost Place
namespace {
struct GhostPlaceB : Behavior {
  void onMouseButton(Module& m, int button, bool down, const GameSnapshot& snap) override {
    if (!m.enabled.load() || !down || button != 1) return;
    Game* g = client().game();
    if (!g || !snap.inGame || snap.onScreen) return;
    uint64_t ent = g->crosshairEntity();
    if (!ent) return; // no entity in the way: vanilla placement is fine
    const EntityInfo* e = byHandle(snap, ent);
    if (!e || e->kind != EntKind::Player) return;
    bool cobwebOnly = m.bval("ghost-place-cobweb-only");
    auto fits = [&](const std::string& n, bool block) { return contains(lower(n), "cobweb") || (!cobwebOnly && block); };
    const std::string& off = snap.self.offhand.itemName;
    bool offBlock = contains(off, "obsidian") || contains(off, "planks") || contains(off, "stone") || contains(off, "wool") || contains(off, "block");
    // the game itself uses the offhand when the main hand has nothing to place
    if (!fits(snap.self.heldName, snap.self.holdingBlock) &&
        !(m.bval("ghost-place-use-offhand") && !snap.self.offhand.empty && fits(off, offBlock))) return;
    // place into the cell behind the entity, along our look direction
    Vec3 look = mcLookDir(snap.self.yaw, snap.self.pitch);
    Vec3 cell;
    if (!lookPlaceCell(*g, snap, cell) || cellHasPlayer(snap, cell)) {
      look.y = 0; // no block behind them on the crosshair: the floor cell behind their feet
      cell = blockCoord(e->pos + look.normalized() * 1.2f);
    }
    std::string blk = g->blockNameAt(Vec3(cell.x + .5f, cell.y + .5f, cell.z + .5f));
    if (!blk.empty()) return;
    if (placeAt(*g, cell)) client().swallowClick();
  }
};
REGISTER_BEHAVIOR(GhostPlaceB, "ghost-place");
} // namespace

} // namespace grinch::bh::pfx
