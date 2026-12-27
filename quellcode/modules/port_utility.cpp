// Ported the reference client behaviors: the utility / support modules (17). Mechanics
// follow the deobfuscated Java where the Game interface can express them; where it
// can't (render-layer effects, packet events, per-enchantment reads), the closest
// native approximation is used and noted at the site.
#include "modules/port_helpers.h"
#include "modules/own_liquids.h"
#include <cmath>
#include <string>
#include <vector>

namespace grinch::bh::pfx {
using namespace grinch;

#define REGISTER_BEHAVIOR(cls, id) \
  static const bool s_reg_##cls = \
    grinch::Behavior::registerBehavior(id, [] { return std::unique_ptr<grinch::Behavior>(new cls()); })

namespace {

// Swap helper: switch to a hotbar item through the shared inventory manager, so
// modules take turns on the hotbar instead of fighting over it (the reference's
// InvManager discipline: one real switch per window, original slot restored by
// release/housekeep). prevSlot mirrors the player's real pre-swap slot for
// callers that read it as a "currently swapped" flag.
struct Swapper {
  int prevSlot = -1;
  bool swapTo(Game& g, const PlayerInfo& p, const char* frag, uint64_t revertMs = 600) {
    return swapTo(g, p, hotbarFind(p, frag), revertMs);
  }
  bool swapTo(Game& g, const PlayerInfo& p, int idx, uint64_t revertMs = 600) {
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

// First block our view ray hits (within 5 blocks); returns its registry name,
// "" when nothing does. blockOut receives the block's coordinates.
inline std::string raycastBlock(Game& g, const GameSnapshot& s, Vec3& blockOut) {
  Vec3 dir = mcLookDir(s.self.yaw, s.self.pitch);
  for (float t = 0.2f; t <= 5.f; t += 0.1f) {
    Vec3 q = s.self.eye + dir * t;
    std::string n = g.blockNameAt(q);
    if (!n.empty()) { blockOut = blockCoord(q); return n; }
  }
  return {};
}

inline bool holdingEmptyBucket(const PlayerInfo& p) {
  return isId(lower(p.heldName), "bucket"); // water_/lava_ variants place, only empty scoops
}

inline std::string genName() {
  static const char* a[] = {"Swift", "Calm", "Bold", "Pale", "Iron", "Frost", "Ember", "Void", "Dusk", "Wisp"};
  static const char* b[] = {"fang", "blade", "wing", "shade", "stone", "brook", "hart", "fell", "crest", "born"};
  return std::string(a[rng().irange(0, 9)]) + b[rng().irange(0, 9)] + std::to_string(rng().irange(10, 99));
}

} // namespace

// ==================================================================== AntiTrap
namespace {
struct AntiTrapB : Behavior {
  uint64_t noteAt_ = 0;
  bool wasScreen_ = false;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;

    const bool all = m.bval("antitrap-discard-existing"), fresh = m.bval("antitrap-cancel-spawn-packets");
    float range = m.fval("antitrap-range");
    for (auto& e : s.entities) {
      if (e.dead || distTo(s, e) > range) continue;
      std::string n = lower(e.typeName);
      bool bait = (m.bval("antitrap-entities-armor-stands") && contains(n, "armor_stand")) ||
                 (m.bval("antitrap-entities-minecarts") && contains(n, "minecart")) ||
                 (m.bval("antitrap-entities-item-frames") && (contains(n, "item_frame") || contains(n, "painting"))) ||
                 (m.bval("antitrap-entities-boats") && contains(n, "boat")) ||
                 (m.bval("antitrap-entities-end-crystals") && contains(n, "end_crystal"));
      if (bait) {
        if (nowMs() > noteAt_) { client().notify("Antitrap: bait entities nearby", theme::ORANGE, 2.f); noteAt_ = nowMs() + 4000; }
        if (all || (fresh && e.ageTicks < 10)) g.removeEntity(e.handle);
      }
    }

    // anti-sign: a screen that opens without our inventory/chat key while a sign
    // sits right in front of us = a placed sign-edit screen. Slam it shut.
    if (m.bval("antitrap-anti-sign")) {
      if (s.onScreen && !wasScreen_ && !client().keyDown(keys::K_E) && !client().keyDown(keys::K_T)) {
        Vec3 b;
        if (contains(raycastBlock(g, s, b), "sign")) g.closeScreen();
      }
      wasScreen_ = s.onScreen;
    }
  }
};
REGISTER_BEHAVIOR(AntiTrapB, "antitrap");
} // namespace

// ==================================================================== Auto Armor
namespace {
struct AutoArmorB : Behavior {
  uint64_t nextSwap_ = 0;
  std::string tried_[4]; // worn piece a swap did not get off (Curse of Binding): leave that slot alone

  static int rank(const std::string& id) { // by armor points, then toughness
    static const char* mats[] = {"leather", "copper", "golden", "turtle", "chainmail", "iron", "diamond", "netherite"};
    for (int i = 7; i >= 0; i--) if (contains(id, mats[i])) return i + 1;
    return 0;
  }
  void onEnable(Module&) override { for (auto& t : tried_) t.clear(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused() || !ownInventory(s)) return;
    std::string mode = m.enumVal("auto-armor-mode");
    if (mode == "Inventory" && !s.onScreen) return;            // only inside the screen
    if (mode == "Keybind" && !client().keyDown(m.kval("auto-armor-key"))) return;
    if (nowMs() < nextSwap_) return;

    // One piece per delay window: the best material in the main inventory, then the least
    // damaged. An elytra you wear stays on.
    static const char* frag[4] = {"helmet", "chestplate", "leggings", "boots"}; // menu slots 5-8
    for (int i = 0; i < 4; i++) {
      const std::string& worn = s.self.gear.armor[i];
      if (contains(worn, "elytra") || (!worn.empty() && tried_[i] == worn)) continue;
      int best = -1, bestRank = worn.empty() ? 0 : rank(worn); float bestDmg = worn.empty() ? 1e9f : -1.f;
      for (int j = 0; j < 27; j++) {
        const ItemStackInfo& it = s.self.mainInv[j];
        if (it.empty || !contains(lower(it.itemName), frag[i])) continue;
        // avoid-cursed: enchant ids aren't in the snapshot, so when it's on we
        // only take unenchanted pieces (conservative — skips good enchants too).
        if (m.bval("auto-armor-avoid-cursed") && it.enchanted) continue;
        int r = rank(it.itemName);
        if (r > bestRank || (r == bestRank && it.damage < bestDmg)) { bestRank = r; bestDmg = it.damage; best = j; }
      }
      if (best >= 0) {
        if (worn.empty()) g.clickSlot(9 + best, 0, "QUICK_MOVE"); // only ever fills an empty armor slot
        else {
          g.clickSlot(9 + best, 0, "PICKUP");
          g.clickSlot(5 + i, 0, "PICKUP");
          g.clickSlot(9 + best, 0, "PICKUP");
          tried_[i] = worn;
        }
        nextSwap_ = nowMs() + (uint64_t)m.fval("auto-armor-delay");
        return;
      }
    }
  }
};
REGISTER_BEHAVIOR(AutoArmorB, "auto-armor");
} // namespace

// ==================================================================== Auto Drain
namespace {
struct AutoDrainB : Behavior {
  Timer step_;
  Swapper bucket_;
  int invSlot_ = -1, invHot_ = -1; // inventory SWAP pair for the empty bucket

  bool liquidOk(Module& m, Game& g, const std::string& n, const Vec3& b) {
    std::string ln = lower(n);
    bool isWater = contains(ln, "water"), isLava = contains(ln, "lava");
    if (!isWater && !isLava) return false;
    if (isWater && m.bval("auto-drain-liquid-water")) return true;
    if (isLava && m.bval("auto-drain-liquid-lava")) return true;
    // on-web variants: liquid touching a cobweb
    static const int d[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (auto& dd : d)
      if (contains(lower(g.blockNameAt(Vec3(b.x + (float)dd[0] + 0.5f, b.y + (float)dd[1] + 0.5f, b.z + (float)dd[2] + 0.5f))), "cobweb")) {
        if (isWater && m.bval("auto-drain-liquid-water-on-web")) return true;
        if (isLava && m.bval("auto-drain-liquid-lava-on-web")) return true;
      }
    return false;
  }

  // our own liquid (see own_liquids.h)
  bool ownerOk(Module& m, Game& g, int x, int y, int z) {
    const std::string mode = m.enumVal("auto-drain-own");
    if (mode == "All") return true;
    const int64_t age = liquids::ownAge(g, x, y, z);
    if (mode == "Only Mine") return age >= 0 && age >= (int64_t)m.fval("auto-drain-own-delay");
    return age < 0;
  }

  // The source block a bucket used along this ray picks up: the first one it meets, flowing
  // liquid does not count. stopAtBlocks: any other block in between ends the ray.
  static bool firstSource(Game& g, const Vec3& eye, const Vec3& dir, float reach, bool stopAtBlocks, int out[3]) {
    const float o[3] = { eye.x, eye.y, eye.z }, d[3] = { dir.x, dir.y, dir.z };
    int step[3];
    float next[3], delta[3];
    for (int i = 0; i < 3; i++) {
      out[i] = (int)std::floor(o[i]);
      step[i] = d[i] < 0.f ? -1 : 1;
      delta[i] = std::abs(d[i]) < 1e-6f ? 1e9f : 1.f / std::abs(d[i]);
      next[i] = (d[i] < 0.f ? o[i] - (float)out[i] : (float)out[i] + 1.f - o[i]) * delta[i];
    }
    for (float t = 0.f; t <= reach;) {
      if (liquids::sourceAt(g, out[0], out[1], out[2]) != liquids::None) return true;
      if (stopAtBlocks) {
        std::string n = lower(g.blockNameAt(Vec3((float)out[0] + 0.5f, (float)out[1] + 0.5f, (float)out[2] + 0.5f)));
        if (!n.empty() && !isId(n, "water") && !isId(n, "lava")) return false;
      }
      int k = next[0] < next[1] ? (next[0] < next[2] ? 0 : 2) : (next[1] < next[2] ? 1 : 2);
      t = next[k];
      out[k] += step[k];
      next[k] += delta[k];
    }
    return false;
  }

  void frame(Module&, Game& g, const GameSnapshot& s) override { liquids::update(g, s); } // also while off

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;

    // find the target liquid
    Vec3 liq{};
    bool found = false;
    int c[3];
    auto wanted = [&](int x, int y, int z) {
      Vec3 b((float)x, (float)y, (float)z);
      return liquidOk(m, g, g.blockNameAt(Vec3(b.x + 0.5f, b.y + 0.5f, b.z + 0.5f)), b) && ownerOk(m, g, x, y, z);
    };
    if (m.enumVal("auto-drain-mode") == "Legit") { // whatever the crosshair rests on
      if (firstSource(g, s.self.eye, mcLookDir(s.self.yaw, s.self.pitch), 5.f, true, c) && wanted(c[0], c[1], c[2])) {
        liq = Vec3((float)c[0], (float)c[1], (float)c[2]);
        found = true;
      }
    } else { // Silent Aim: nearest enabled liquid within scoop reach
      float bestD = 4.5f;
      const int bx = (int)std::floor(s.self.pos.x), by = (int)std::floor(s.self.pos.y), bz = (int)std::floor(s.self.pos.z);
      for (int y = by - 2; y <= by + 1; y++)
        for (int x = bx - 3; x <= bx + 3; x++)
          for (int z = bz - 3; z <= bz + 3; z++) {
            Vec3 mid((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f);
            float d = s.self.eye.distTo(mid);
            if (d >= bestD || liquids::sourceAt(g, x, y, z) == liquids::None || !wanted(x, y, z)) continue;
            // another source in front would be scooped instead: fine only if that one is wanted too
            if (d > 0.01f && firstSource(g, s.self.eye, (mid - s.self.eye) * (1.f / d), d, false, c) &&
                (c[0] != x || c[1] != y || c[2] != z) && !wanted(c[0], c[1], c[2])) continue;
            bestD = d;
            liq = Vec3((float)x, (float)y, (float)z);
            found = true;
          }
    }
    if (!found) return;
    if (!step_.elapsed(rangeMs(m, "auto-drain-delay"))) return;

    if (holdingEmptyBucket(s.self)) {
      // scoop it: a bucket picks liquid up along the LOOK ray (liquids are not
      // clickable blocks), so Silent Aim faces it for the use and puts the camera back
      if (m.bval("auto-drain-interact")) {
        bool silent = m.enumVal("auto-drain-mode") == "Silent Aim";
        if (silent) {
          float yaw, pitch;
          anglesTo(s.self.eye, Vec3(liq.x + 0.5f, liq.y + 0.5f, liq.z + 0.5f), yaw, pitch);
          if (!silentFovOk(s, yaw, m.fval("auto-drain-silent-aim-fov"))) return; // outside the FOV: retry
          aimAction(yaw, pitch);
        }
        g.useItem();
        if (silent) silentRestore(s);
        if (m.bval("auto-drain-swap-back")) { // back to what we held before the bucket
          bucket_.back(g, s.self);
          if (invSlot_ >= 0) { g.clickSlot(invSlot_, invHot_, "SWAP"); invSlot_ = -1; invHot_ = -1; }
        }
      }
      step_.reset();
      return;
    }

    // get an empty bucket: hotbar swap, else silent inventory SWAP
    int empty = -1; // not a water or lava bucket
    for (int i = 0; i < 9 && empty < 0; i++)
      if (!s.self.hotbar[i].empty && isId(lower(s.self.hotbar[i].itemName), "bucket")) empty = i;
    if (m.enumVal("auto-drain-swap") == "Normal" && empty >= 0) {
      int before = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
      if (!invq::hold(g, s.self, empty, 600, &bucket_)) return; // switch pending: retry
      bucket_.prevSlot = before; // swapped: scoop on the next window
    } else {
      int inv = -1;
      for (int j = 0; j < 27; j++)
        if (isId(lower(s.self.mainInv[j].itemName), "bucket") && !s.self.mainInv[j].empty) { inv = j; break; }
      if (inv >= 0) {
        invSlot_ = 9 + inv; invHot_ = s.self.hotbarIndex; // invSlot_ = menu slot
        swapToHotbar(g, invSlot_, s.self.hotbarIndex);
      } else if (m.bval("auto-drain-fallback-to-cobweb")) {
        // no bucket left: cap the liquid with cobweb instead
        int web = hotbarFind(s.self, "cobweb");
        if (web >= 0 && invq::hold(g, s.self, web, 600, this)) { // retry next tick when rate-limited
          g.useItemOn(Vec3(liq.x + 0.5f, liq.y + 0.5f, liq.z + 0.5f), liq, 1);
          invq::release(g, s.self);
          step_.reset();
        }
        return;
      } else return;
    }
    step_.reset();
  }

  void onDisable(Module& m) override {
    if (Game* g = client().game()) {
      bucket_.back(*g, client().snap().self);
      if (invSlot_ >= 0) g->clickSlot(invSlot_, invHot_, "SWAP");
    }
    invSlot_ = -1; invHot_ = -1;
    (void)m;
  }
};
REGISTER_BEHAVIOR(AutoDrainB, "auto-drain");
} // namespace

// ==================================================================== Auto Elytra
namespace {
struct AutoElytraB : Behavior {
  bool armed_ = false;
  bool triedEquip_ = false, gliding_ = false;
  Timer step_;
  uint64_t startedAt_ = 0, spaceNext_ = 0;
  KeyEdge space_;
  uint64_t rocketAt_ = 0; // last rocket we fired
  // one rocket at a time: ours pushes for about a second
  bool boosting(const GameSnapshot& s) const {
    if (nowMs() - rocketAt_ < 400) return true; // may not be spawned on our side yet
    for (auto& e : s.entities)
      if (contains(e.typeName, "firework_rocket") && distTo(s, e) < 4.f) return true;
    return false;
  }

  void onEnable(Module& m) override { triedEquip_ = false; gliding_ = false; armed_ = false; startedAt_ = 0; spaceNext_ = 0; (void)m; }
  void onDisable(Module& m) override { triedEquip_ = false; gliding_ = false; (void)m; }

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!startedAt_) startedAt_ = nowMs();

    // 1) equip: swap an elytra into the chest slot (menu slot 6), whatever is worn there.
    if (!triedEquip_) {
      triedEquip_ = true; // already worn or none around
      step_.reset();
      int hot = hotbarFind(s.self, "elytra"), inv = invFind(s.self, "elytra");
      if (hot >= 0) { g.clickSlot(6, hot, "SWAP"); return; }
      if (inv >= 0) {
        int via = s.self.hotbarIndex;
        g.clickSlot(inv, via, "SWAP"); // through the held slot, which gets its item back
        g.clickSlot(6, via, "SWAP");
        g.clickSlot(inv, via, "SWAP");
        return;
      }
    }

    // 2) takeoff: jump (optional), then a synthetic jump-press while falling —
    //    vanilla reads that fresh press as "start gliding".
    if (!gliding_) {
      if (m.bval("auto-elytra-require-land") && !s.self.onGround && !armed_) return; // not in the middle of a fall
      if (!step_.elapsed(rangeMs(m, "auto-elytra-delay"))) return;
      if (s.self.onGround) { armed_ = true; if (m.bval("auto-elytra-auto-jump")) { g.jump(); step_.reset(); } return; }
      if (!s.self.onGround && s.self.velocity.y < -0.1f) {
        g.setKey(keys::K_SPACE, false);
        g.jump();
        gliding_ = true;
        startedAt_ = nowMs(); // Fly Time counts from the takeoff
        step_.reset();
      }
      return;
    }

    // 3) firework boost while gliding (airborne, not climbing).
    bool airborne = !s.self.onGround;
    if (!airborne && nowMs() - startedAt_ > 300) { gliding_ = false; return; } // landed: ready for the next jump
    if (m.bval("auto-elytra-firework") && airborne && !boosting(s) && step_.elapsed(rangeMs(m, "auto-elytra-delay"))) {
      Swapper fw;
      if (fw.swapTo(g, s.self, "firework")) {
        g.useItem();
        fw.back(g, s.self);
        rocketAt_ = nowMs();
        step_.reset();
      }
    }

    // space-triggered rockets while gliding (cooldown range re-rolled per rocket).
    if (m.bval("auto-elytra-firework-on-space") && airborne && space_.pressed(keys::K_SPACE) && nowMs() >= spaceNext_) {
      Swapper fw;
      if (fw.swapTo(g, s.self, "firework")) {
        g.useItem();
        fw.back(g, s.self);
        rocketAt_ = nowMs();
        spaceNext_ = nowMs() + rangeMs(m, "auto-elytra-space-cooldown");
      }
    }

    // auto-disable after the configured flight time.
    if (m.bval("auto-elytra-auto-disable") && nowMs() - startedAt_ > (uint64_t)m.fval("auto-elytra-fly-time"))
      client().setModuleEnabled(&m, false);
  }
};
REGISTER_BEHAVIOR(AutoElytraB, "auto-elytra");
} // namespace

// ==================================================================== Auto Jump Reset
namespace {
struct AutoJumpResetB : Behavior {
  uint64_t lastHurt_ = 0;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (combat().lastHurtMs == lastHurt_) return;
    lastHurt_ = combat().lastHurtMs;
    if (nowMs() - combat().lastHurtMs > 300) return; // stale
    // jump on the hit: resets the sprint-KB coupling so the punch throws you less.
    if (rng().next01() * 100.f > m.fval("auto-jump-reset-chance")) return;
    if (!s.self.onGround) return;
    g.jump();
    g.setSprint(true);
  }
  void onDisable(Module& m) override { lastHurt_ = 0; (void)m; }
};
REGISTER_BEHAVIOR(AutoJumpResetB, "auto-jump-reset");
} // namespace

// ==================================================================== Auto Loot
namespace {
struct AutoLootB : Behavior {
  KeyEdge key_;
  bool active_ = false, driving_ = false;
  uint64_t until_ = 0, nextDrop_ = 0;

  void stop(Game& g) { // only when we were the ones walking: the player's own keys stay his
    if (driving_) releaseDriveKeys(g);
    driving_ = false;
  }
  void onDisable(Module& m) override {
    if (Game* g = client().game()) stop(*g);
    active_ = false;
    (void)m;
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || s.onScreen || client().gameplayPaused()) { stop(g); return; }

    int bind = m.kval("auto-loot-key");
    if (bind) {
      if (key_.pressed(bind)) { active_ = !active_; if (active_) until_ = nowMs() + 8000; }
    } else active_ = true; // unbound: run while the module is on
    if (active_ && until_ && nowMs() > until_) active_ = false;
    if (!active_) { stop(g); return; }

    int totems = 0, pearls = 0; // pearls in stacks
    auto count = [&](const ItemStackInfo& it) {
      if (it.empty) return;
      if (contains(it.itemName, "totem")) totems += it.count;
      if (contains(it.itemName, "ender_pearl")) pearls++;
    };
    for (auto& it : s.self.hotbar) count(it);
    for (auto& it : s.self.mainInv) count(it);
    count(s.self.offhand);
    const int maxTotems = (int)m.fval("auto-loot-min-totems"), maxPearls = (int)m.fval("auto-loot-min-pearls");

    // walk to the nearest ground item
    const EntityInfo* best = nullptr;
    float bd = 16.f;
    for (auto& e : s.entities) {
      if (e.kind != EntKind::Item || e.dead) continue;
      // enough of it: running after it would only undo the drop below
      if (contains(e.itemId, "totem") ? totems >= maxTotems : contains(e.itemId, "ender_pearl") && pearls >= maxPearls) continue;
      float d = distTo(s, e);
      if (d < bd) { bd = d; best = &e; }
    }
    if (best && bd > 0.8f) {
      float yaw, pitch;
      anglesTo(s.self.eye, effPos(s, *best), yaw, pitch);
      driveKeys(g, s, yaw);
      driving_ = true;
      return;
    }
    stop(g);

    // loot caps: drop the extras once everything is picked up
    if (nowMs() < nextDrop_) return;
    bool totem = contains(s.self.heldName, "totem") && totems > maxTotems;
    if (totem || (contains(s.self.heldName, "ender_pearl") && pearls > maxPearls)) {
      g.dropHeld(true);
      nextDrop_ = nowMs() + 250 + rangeMs(m, "auto-loot-delay"); // 250: until the slot reads empty
    }
  }
};
REGISTER_BEHAVIOR(AutoLootB, "auto-loot");
} // namespace

// ==================================================================== Auto Pickaxe
namespace {
struct AutoPickaxeB : Behavior {
  bool swapped_ = false;
  int prevSlot_ = -1, invSlot_ = -1, invHot_ = -1;
  uint64_t next_ = 0;

  void restore(Game& g, const PlayerInfo& p) {
    if (!swapped_) return;
    if (prevSlot_ >= 0) invq::release(g, p);
    else if (invSlot_ >= 0) g.clickSlot(invSlot_, invHot_, "SWAP");
    prevSlot_ = -1; invSlot_ = -1; invHot_ = -1;
    swapped_ = false;
  }
  void onDisable(Module& m) override {
    if (Game* g = client().game()) restore(*g, client().snap().self);
    (void)m;
  }

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) { restore(g, s.self); return; }
    // swap out whatever you're holding while a dig is in progress so the sword
    // never eats the durability, and put it back when the dig ends.
    // Not the dig progress: the switch itself resets it, and the pickaxe went straight back.
    Vec3 b;
    std::string under = s.onScreen ? "" : raycastBlock(g, s, b);
    bool below = !under.empty() && b.y < s.self.pos.y - 0.5f && std::abs(b.x + 0.5f - s.self.pos.x) < 0.8f && std::abs(b.z + 0.5f - s.self.pos.z) < 0.8f;
    bool held = client().mouseDown(0);
    if (swapped_ ? !held && !(below && !m.bval("auto-pickaxe-only-when-mining")) : !below || (!held && m.bval("auto-pickaxe-only-when-mining"))) {
      restore(g, s.self);
      return;
    }
    if (swapped_ || holdingLike(s.self, "pickaxe")) return;
    if (nowMs() < next_) return;

    // least-damaged pickaxe in the hotbar
    int slot = -1; float bd = 1e9f;
    for (int i = 0; i < 9; i++) {
      const ItemStackInfo& it = s.self.hotbar[i];
      if (it.empty || !contains(lower(it.itemName), "pickaxe")) continue;
      if (it.damage < bd) { bd = it.damage; slot = i; }
    }
    if (slot >= 0) {
      int prev = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
      if (!invq::hold(g, s.self, slot, 3600000, this)) return; // held until the dig ends; busy: next tick
      prevSlot_ = prev;
      swapped_ = true;
    } else if (m.bval("auto-pickaxe-from-inventory")) {
      int inv = -1; bd = 1e9f;
      for (int j = 0; j < 27; j++) {
        const ItemStackInfo& it = s.self.mainInv[j];
        if (it.empty || !contains(lower(it.itemName), "pickaxe")) continue;
        if (it.damage < bd) { bd = it.damage; inv = j; }
      }
      if (inv >= 0) {
        invSlot_ = 9 + inv; invHot_ = s.self.hotbarIndex; // invSlot_ = menu slot
        swapToHotbar(g, invSlot_, s.self.hotbarIndex);
        swapped_ = true;
      }
    }
    if (swapped_) next_ = nowMs() + rangeMs(m, "auto-pickaxe-delay");
  }
};
REGISTER_BEHAVIOR(AutoPickaxeB, "auto-pickaxe");
} // namespace

// ==================================================================== Auto Pot
namespace {
struct AutoPotB : Behavior {
  Timer cool_;
  Swapper pot_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (s.self.health > m.fval("auto-pot-health")) return;
    bool holding = contains(lower(s.self.heldName), "splash_potion");
    if (m.enumVal("auto-pot-mode") == "While Holding" && !holding) return;
    if (!cool_.elapsed(800)) return; // gap between throws
    // a healing potion if there is one, any other splash potion only without one
    int heal = -1;
    for (int i = 0; i < 9 && heal < 0; i++) {
      const ItemStackInfo& it = s.self.hotbar[i];
      if (contains(it.itemName, "splash_potion") && healName(lower(it.display))) heal = i;
    }
    if (heal >= 0 ? heal != s.self.hotbarIndex && !pot_.swapTo(g, s.self, heal)
                  : !holding && !pot_.swapTo(g, s.self, "splash_potion")) return;
    // throw straight up at the configured pitch so it lands on us; the camera
    // itself never moves.
    float sy = s.self.yaw, sp = s.self.pitch;
    rot::snap(s.self.yaw, m.fval("auto-pot-pitch"));
    g.useItem();
    rot::snap(sy, sp);
    pot_.back(g, s.self);
    cool_.reset();
  }
  void onDisable(Module& m) override {
    if (Game* g = client().game()) pot_.back(*g, client().snap().self);
    (void)m;
  }
};
REGISTER_BEHAVIOR(AutoPotB, "auto-pot");
} // namespace

// ==================================================================== Auto Text
namespace {
struct AutoTextB : Behavior {
  bool pending_ = false;
  void onEnable(Module& m) override { pending_ = true; (void)m; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load() || !pending_) return;
    if (!s.inGame || client().gameplayPaused()) return;
    g.sendChat(m.sval("auto-text-text")); // leading / routes as a command
    pending_ = false;
    client().setModuleEnabled(&m, false); // one-shot: every bind press sends once
  }
};
REGISTER_BEHAVIOR(AutoTextB, "auto-text");
} // namespace

// ==================================================================== Enemy Faker
namespace {
struct EnemyFakerB : Behavior {
  uint64_t last_ = 0;
  void onEnable(Module&) override { last_ = 0; }
  // the one we fight is called by the fake name everywhere the game draws it, until the next one
  void frame(Module& m, Game&, const GameSnapshot& s) override {
    if (!m.enabled.load() || !s.inGame) return;
    const EntityInfo* t = tgt::primary(s);
    if (!t || t->kind != EntKind::Player) t = tgt::attacker(s);
    if (t) last_ = t->handle;
    else t = byHandle(s, last_);
    std::string fake = m.sval("enemy-faker-name");
    if (t && !t->name.empty() && !fake.empty()) client().aliases.push_back({t->name, fake});
  }
  // A target-tag overlay with a fully configurable fake identity.
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !s.inGame) return;
    std::string tag = std::string(m.sval("enemy-faker-name")) + " [" + m.sval("enemy-faker-gamemode") + "]";
    std::string tier = m.enumVal("enemy-faker-tier");
    if (tier != "None") tag += " " + tier;
    float sz = 16.f;
    Vec2 ts = dl.textSize(tag, sz);
    Vec2 p(s.windowW * 0.5f - ts.x * 0.5f, s.windowH - 96.f);
    dl.rectFilled(Vec2(p.x - 10.f, p.y - 5.f), Vec2(p.x + ts.x + 10.f, p.y + ts.y + 5.f), 0xB40F0F12u, 8.f);
    dl.rectFilled(Vec2(p.x - 10.f, p.y + ts.y + 1.f), Vec2(p.x + ts.x + 10.f, p.y + ts.y + 4.f), theme::accent(), 2.f);
    dl.text(p, tag, 0xFFE8E6E3u, sz);
  }
};
REGISTER_BEHAVIOR(EnemyFakerB, "enemy-faker");
} // namespace

// ==================================================================== Fast EXP
namespace {
struct FastExpB : Behavior {
  Timer step_;
  Swapper sw_;
  int invSlot_ = -1, invHot_ = -1;
  void onDisable(Module& m) override {
    if (Game* g = client().game()) finish(m, *g, client().snap().self);
  }
  void finish(Module& m, Game& g, const PlayerInfo& p) {
    bool back = m.bval("fast-exp-swap-back");
    sw_.finish(g, p, back);
    if (invSlot_ >= 0 && back) g.clickSlot(invSlot_, invHot_, "SWAP");
    invSlot_ = -1; invHot_ = -1;
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || s.onScreen || client().gameplayPaused()) return;

    bool holding = contains(lower(s.self.heldName), "experience_bottle");
    std::string mode = m.enumVal("fast-exp-mode");
    // Manual: bottle spam while you hold RMB. Automatic: keep throwing while on
    // (per-armor Mending damage isn't in the snapshot — the bottles mend whatever
    // has Mending, at full throw rate).
    bool active = mode == "Automatic" || (client().mouseDown(1) && holding);
    if (!active) return;
    if (!step_.elapsed(rangeMs(m, "fast-exp-delay"))) return;

    if (!holding) {
      if (!sw_.swapTo(g, s.self, "experience_bottle")) {
        int inv = -1;
        for (int j = 0; j < 27; j++)
          if (!s.self.mainInv[j].empty && contains(lower(s.self.mainInv[j].itemName), "experience_bottle")) { inv = j; break; }
        if (hotbarFind(s.self, "experience_bottle") >= 0) return; // another module just switched: next tick
        if (inv < 0 || !m.bval("fast-exp-from-inventory")) { finish(m, g, s.self); return; } // all used up
        if (invSlot_ >= 0) { // the next stack goes into the same slot, the item parked there comes along
          g.clickSlot(inv + 9, invHot_, "SWAP");
          step_.reset();
          return;
        }
        invSlot_ = 9 + inv; invHot_ = s.self.hotbarIndex; // invSlot_ = menu slot
        swapToHotbar(g, invSlot_, s.self.hotbarIndex);
      }
    }

    if (m.bval("fast-exp-rotate-down")) { // pitch up so bottles rain onto us; camera stays
      float sy = s.self.yaw, sp = s.self.pitch;
      rot::snap(s.self.yaw, 75.f);
      g.useItem();
      rot::snap(sy, sp);
    } else {
      g.useItem();
    }
    step_.reset();
  }
};
REGISTER_BEHAVIOR(FastExpB, "fast-exp");
} // namespace

// ==================================================================== Freecam
namespace {
struct FreecamB : Behavior {
  bool active_ = false;
  void onEnable(Module&) override {
    client().setModuleEnabled(client().mm().byId("freelook"), false);
  }
  void onDisable(Module&) override {
    if (active_)
      if (Game* g = client().game()) g->setFreecam(false);
    active_ = false;
  }
  void frame(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    const Setting* freeze = m.find("freecam-freeze-body");
    if (s.inGame && g.setFreecam(true,
                                std::clamp(m.fval("freecam-speed"), 0.2f, 5.f),
                                std::clamp(m.fval("freecam-vertical"), 0.2f, 4.f),
                                !freeze || freeze->b)) {
      active_ = true;
    } else {
      if (active_) g.setFreecam(false);
      active_ = false;
      client().setModuleEnabled(&m, false);
    }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !m.bval("freecam-render-previous") || !s.inGame) return;
    Vec3 p = s.self.pos; // where your body actually is
    Box3 b{Vec3(p.x - 0.3f, p.y, p.z - 0.3f), Vec3(p.x + 0.3f, p.y + 1.8f, p.z + 0.3f)};
    drawBox3D(dl, s, b, theme::accent(), 1.5f);
  }
};
REGISTER_BEHAVIOR(FreecamB, "freecam");
} // namespace

// ==================================================================== Name Hider
namespace {
struct NameHiderB : Behavior {
  std::string fake_;
  uint64_t nextRoll_ = 0;
  bool rolled_ = false; // fake_ is a random one
  void onEnable(Module&) override { rolled_ = false; }
  void frame(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame) return;
    if (m.enumVal("name-hider-mode") == "Custom") {
      fake_ = m.sval("name-hider-custom-name");
      rolled_ = false;
    } else if (!rolled_ || (m.bval("name-hider-randomize") && nowMs() >= nextRoll_)) {
      rolled_ = true;
      fake_ = genName();
      nextRoll_ = nowMs() + (uint64_t)m.fval("name-hider-speed");
    }
    // the game draws every text through GrinchTextHook, which applies the aliases
    if (!fake_.empty() && !s.self.name.empty()) client().aliases.push_back({s.self.name, fake_});
    (void)g;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !s.inGame || fake_.empty()) return;
    dl.text(Vec2(12.f, s.windowH - 26.f), "you: " + fake_, 0x90FFFFFFu, 13.f);
  }
};
REGISTER_BEHAVIOR(NameHiderB, "name-hider");
} // namespace

// ==================================================================== Parkour
namespace {
struct ParkourB : Behavior {
  float threshold_ = -1.f;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!s.self.onGround) return; // mid-jump already

    int fwd = (client().keyDown(keys::K_W) ? 1 : 0) - (client().keyDown(keys::K_S) ? 1 : 0);
    int strafe = (client().keyDown(keys::K_D) ? 1 : 0) - (client().keyDown(keys::K_A) ? 1 : 0);
    if (!fwd && !strafe) { threshold_ = -1.f; return; } // standing: re-roll next approach
    if (threshold_ < 0.f) threshold_ = (float)rng().range(m.fval("parkour-distance-min"), m.fval("parkour-distance-max"));

    // movement heading from the keys
    Vec3 f = mcLookDir(s.self.yaw, 0.f);          // horizontal forward
    Vec3 r(-f.z, 0.f, f.x);                        // cross(f, up)
    Vec3 dir = f * (float)fwd + r * (float)strafe;
    if (dir.length() < 0.01f) return;
    dir = dir.normalized();

    // distance to the block edge ahead (floor disappears)
    float edge = -1.f;
    for (float d = 0.1f; d <= 3.f; d += 0.1f) {
      Vec3 q(s.self.pos.x + dir.x * d, s.self.pos.y - 0.6f, s.self.pos.z + dir.z * d);
      if (!g.blockAt(q)) { edge = d; break; }
    }
    if (edge < 0.f || edge > threshold_) return;
    g.jump(); // last-moment jump maximizes the gap covered
    threshold_ = -1.f; // re-roll for the next edge
  }
};
REGISTER_BEHAVIOR(ParkourB, "parkour");
} // namespace

// ==================================================================== Potion Refill
namespace {
struct PotionRefillB : Behavior {
  bool had_[9] = {}; // which hotbar slots held a potion last tick
  uint64_t next_ = 0;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;

    // refill the slots a potion just vanished from (drunk/thrown)
    if (nowMs() < next_) {
      for (int i = 0; i < 9; i++)
        had_[i] = !s.self.hotbar[i].empty && contains(lower(s.self.hotbar[i].itemName), "splash_potion");
      return;
    }
    for (int i = 0; i < 9; i++) {
      bool has = !s.self.hotbar[i].empty && contains(lower(s.self.hotbar[i].itemName), "splash_potion");
      if (had_[i] && !has && s.self.hotbar[i].empty) {
        // find a potion stack in the main inventory (heal-only if configured)
        for (int j = 0; j < 27; j++) {
          const ItemStackInfo& it = s.self.mainInv[j];
          if (it.empty || !contains(lower(it.itemName), "splash_potion")) continue;
          if (m.bval("potion-refill-health-pot-only") && !healName(lower(it.display))) continue;
          g.clickSlot(mainMenuSlot(s, j), i, "SWAP");
          next_ = nowMs() + rangeMs(m, "potion-refill-delay");
          break;
        }
      }
      had_[i] = has;
    }
  }
};
REGISTER_BEHAVIOR(PotionRefillB, "potion-refill");
} // namespace

// ==================================================================== Render Optimizer
namespace {
struct RenderOptimizerB : Behavior {
  // hurt-cam / fire overlay / particles / GUI tints / scoreboard / title /
  // hotbar-text / loading-screen are all vanilla render-layer effects — the
  // natives here are the light and weather halves.
  bool clear_ = false;
  void weather(Game& g, bool on) {
    if (on) g.setWeather(0.f, 0.f);
    else if (clear_) g.setWeather(-1.f, -1.f); // the server's weather again
    clear_ = on;
  }
  void onDisable(Module&) override {
    if (Game* g = client().game()) { fullBright(*g, this, false); weather(*g, false); }
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    fullBright(g, this, m.bval("render-optimizer-full-bright"));
  }
  // every frame: the server raises the level again while the weather changes
  void frame(Module& m, Game& g, const GameSnapshot& s) override {
    if (m.enabled.load() && s.inGame) weather(g, m.bval("render-optimizer-remove-weather"));
  }
};
REGISTER_BEHAVIOR(RenderOptimizerB, "render-optimizer");
} // namespace

// ==================================================================== Streamer Mode
namespace {
struct StreamerModeB : Behavior {
  std::unordered_map<std::string, std::string> given_; // an alias stays with its player
  std::vector<std::string> names_;
  std::string style_;
  uint64_t nextList_ = 0;
  int count_ = 0;
  bool hidTags_ = false;
  void onEnable(Module&) override { given_.clear(); count_ = 0; nextList_ = 0; }
  void frame(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load() || !s.inGame) return;
    std::string prefix = m.sval("streamer-mode-prefix"), mode = m.enumVal("streamer-mode-mode");
    if (style_ != prefix + "/" + mode) { style_ = prefix + "/" + mode; given_.clear(); count_ = 0; }
    if (nowMs() >= nextList_) { nextList_ = nowMs() + 500; names_ = g.onlinePlayers(); }
    if (names_.empty()) { g.setNametagsVisible(false); hidTags_ = true; return; } // no text hook here: hide the tags instead
    auto add = [&](const std::string& real) {
      if (real.empty()) return;
      if (real == s.self.name ? !m.bval("streamer-mode-include-self") : m.bval("streamer-mode-exclude-friends") && friends.isFriend(real)) return;
      std::string& alias = given_[real];
      if (alias.empty()) alias = prefix + (mode == "Random" ? genName() : std::to_string(++count_));
      client().aliases.push_back({real, alias});
    };
    for (auto& n : names_) add(n);
  }
  void onDisable(Module&) override {
    if (Game* g = client().game(); g && hidTags_) g->setNametagsVisible(true);
    hidTags_ = false;
  }
};
REGISTER_BEHAVIOR(StreamerModeB, "streamer-mode");
} // namespace

} // namespace grinch::bh::pfx
