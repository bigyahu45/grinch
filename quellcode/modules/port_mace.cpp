// Ported the reference client behaviors: the mace / spear / pearl / wind-charge combat
// families (23 modules). Mechanics follow the deobfuscated Java: fall-distance
// tracked dives, randomized delay ranges per action, swap + swap-back around each
// step, silent vs legit rotations, and trajectory simulation for pearl modules.
#include "modules/port_helpers.h"
#include "modules/heart_math.h"
#include <cmath>
#include <vector>

namespace grinch::bh::pfx {
using namespace grinch;

#define REGISTER_BEHAVIOR(cls, id) \
  static const bool s_reg_##cls = \
    grinch::Behavior::registerBehavior(id, [] { return std::unique_ptr<grinch::Behavior>(new cls()); })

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

// Fall distance since leaving the ground (peak Y tracking, the reference's fall tracker).
struct FallTracker {
  float peakY_ = 0;
  bool air_ = false;
  float update(const PlayerInfo& p) {
    if (p.onGround) { air_ = false; return 0.f; }
    if (!air_) { air_ = true; peakY_ = p.pos.y; }
    peakY_ = std::max(peakY_, p.pos.y);
    return peakY_ - p.pos.y;
  }
};

// Simulate a thrown pearl / wind charge (initial speed ~1.5 blocks/tick,
// gravity 0.03/tick, 0.99 drag). Optionally records the flight path.
inline Vec3 simulatePearl(const Vec3& pos, const Vec3& v0, int maxTicks, std::vector<Vec3>* path = nullptr) {
  Vec3 p = pos, v = v0;
  if (path) path->push_back(p);
  for (int i = 0; i < maxTicks; i++) {
    v.y -= 0.03f;
    v = v * 0.99f;
    p = p + v;
    if (path) path->push_back(p);
    if (Game* g = client().game()) {
      if (g->blockAt(p)) return p;
    }
  }
  return p;
}

// Flat 3D ring drawn through the projection helper (range circles).
inline void drawRing3D(DrawList& dl, const GameSnapshot& s, const Vec3& c, float r, uint32_t col, float th) {
  Vec2 prev;
  bool have = false;
  for (int i = 0; i <= 28; i++) {
    float a = (float)i / 28.f * 6.2831853f;
    Vec2 p;
    Vec3 w(c.x + std::cos(a) * r, c.y, c.z + std::sin(a) * r);
    if (w2s(s, w, p)) {
      if (have) dl.line(prev, p, col, th);
      prev = p;
      have = true;
    } else {
      have = false;
    }
  }
}

inline float horizDist(const Vec3& a, const Vec3& b) {
  return Vec3(a.x - b.x, 0.f, a.z - b.z).length();
}
inline uint32_t withAlpha(uint32_t rgb, float alpha255) {
  return (((uint32_t)std::max(0.f, std::min(255.f, alpha255)) & 0xFF) << 24) | (rgb & 0xFFFFFF);
}
// ============================================================ Auto Mace
namespace {
struct AutoMaceB : Behavior {
  static constexpr float kSmash = 1.5f; // the game's own minimum for a smash attack
  static constexpr uint64_t kHoldMs = 400; // renewed every tick: a dive that is called off gives the slot back
  static constexpr uint64_t kLostMs = 1000; // out of sight this long: the target is gone
  Timer step_;
  Swapper swap_;
  int stage_ = 0;          // 0 waiting, 1 axe out (stun slam), 4 shield done
  bool expanded_ = false;
  bool elytraOff_ = false; // one click per flight: a second one would put it back on
  float roll_ = -1.f;      // one stun slam roll per hit
  uint64_t seenAttack_ = 0;
  uint64_t chain_ = 0;     // who we hit and stay on until they are gone
  uint64_t nearAt_ = 0;    // when that target was last around
  uint64_t backAt_ = 0;    // the fight is over, the slot goes back at this time
  bool maceSeen_ = false;  // the mace really was in hand, so another slot now is the player's choice
  bool hitThisFall_ = false;
  float lastFall_ = 0.f;   // how deep the last hit fell, 0 = no smash
  float top_ = 0.f;        // highest point since the ground or the last hit

  uint64_t aimAt_ = 0;     // Aim Help: the camera turns to this one ...
  uint64_t aimUntil_ = 0;  // ... renewed every tick
  uint64_t readyAt_ = 0, readyUntil_ = 0; // mace in hand, only the crosshair is missing
  float readyFall_ = 0.f;

  void onEnable(Module& m) override {
    reset(); chain_ = backAt_ = aimAt_ = readyAt_ = 0;
    if (client().inGame() && !m.bval("auto-mace-trigger"))
      client().notify("Auto Mace only takes the mace out: Auto Hit is off, so you have to hit yourself", theme::ORANGE);
  }
  // Every frame, so that the turn is smooth. Follows where the target is now.
  void frame(Module& m, Game& g, const GameSnapshot& s) override {
    if (readyAt_ && (nowMs() > readyUntil_ || !m.enabled.load() || !s.inGame || s.onScreen || s.self.onGround || client().gameplayPaused())) readyAt_ = 0;
    if (readyAt_ && g.crosshairEntity() == readyAt_ && atk::mayAttack(50) && isId(s.self.hotbar[std::clamp(s.self.hotbarIndex, 0, 8)].itemName, "mace")) {
      const uint64_t to = readyAt_;
      g.attack(to);
      registerAttack(to);
      landed(m, g, s.self, to, readyFall_);
    }
    if (!aimAt_ || nowMs() > aimUntil_ || !m.enabled.load() || !s.inGame || client().gameplayPaused()) { aimAt_ = 0; return; }
    const EntityInfo* t = byHandle(s, aimAt_);
    if (!t) return;
    float yaw = 0, pitch = 0;
    const Vec3 at = aimPoint(s, *t, true);
    anglesTo(s.self.eye, at, yaw, pitch);
    // the faster the fall, the faster the target sweeps through the view just before the hit
    const float drop = std::max(0.f, -s.self.velocity.y - 0.6f);
    rot::look(yaw, pitch, rot::Prio::Combat, std::min(50.f, 12.f + 28.f * drop));
    rot::anchor(t->handle, Vec3(at.x - t->pos.x, at.y - t->pos.y, at.z - t->pos.z));
  }
  void onDisable(Module&) override {
    aimAt_ = readyAt_ = 0;
    if (Game* g = client().game()) {
      normalReach(*g);
      swap_.back(*g, client().snap().self);
    }
    reset(); chain_ = backAt_ = 0;
  }
  void reset() { stage_ = 0; elytraOff_ = maceSeen_ = hitThisFall_ = false; roll_ = -1.f; swap_.prevSlot = -1; }
  void normalReach(Game& g) {
    if (expanded_) g.setReach(3.f);
    expanded_ = false;
  }
  // Nobody left to hit: the slot goes back after its delay.
  void finish(Module& m, Game& g, const PlayerInfo& me) {
    normalReach(g);
    const int slot = invq::wantedSlot();
    if (swap_.prevSlot >= 0 && invq::originalSlot() >= 0 && slot >= 0 && m.bval("auto-mace-swap-back")) {
      const uint64_t wait = (uint64_t)m.fval("auto-mace-swap-back-delay");
      invq::hold(g, me, slot, wait + kHoldMs, this);
      backAt_ = nowMs() + wait;
    } else {
      swap_.keep();
    }
    const int prev = swap_.prevSlot;
    const bool hit = hitThisFall_;
    reset();
    swap_.prevSlot = prev;
    hitThisFall_ = hit;
    chain_ = 0;
  }
  // The one we already hit, while they are alive and around. Ends the chain otherwise.
  const EntityInfo* chained(Module& m, Game& g, const GameSnapshot& s) {
    if (!chain_) return nullptr;
    const PlayerInfo& me = s.self;
    const EntityInfo* t = byHandle(s, chain_);
    const uint64_t now = nowMs();
    const bool around = t && horizDist(me.pos, t->pos) <= 16.f && std::abs(me.pos.y - t->pos.y) <= 48.f;
    if (around) nearAt_ = now;
    const bool dead = t && (t->dead || t->health <= 0.f);
    if (dead || (t && t->friend_) || me.health <= 0.f || !m.bval("auto-mace-keep-macing") || now - nearAt_ > kLostMs) {
      finish(m, g, me);
      return nullptr;
    }
    // The player picked another slot (to eat, to fly): theirs until the next dive.
    const int want = invq::originalSlot() >= 0 ? invq::wantedSlot() : -1;
    if (want >= 0 && isId(me.hotbar[want].itemName, "mace")) {
      if (me.hotbarIndex == want) maceSeen_ = true;
      else if (maceSeen_) {
        swap_.keep();
        finish(m, g, me);
        return nullptr;
      }
    } else {
      maceSeen_ = false;
    }
    return around ? t : nullptr;
  }

  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) { maceSeen_ = false; return; }
    const PlayerInfo& me = s.self;
    const bool grounded = me.onGround || me.inWater;
    if (backAt_) {
      if (nowMs() < backAt_) return;
      swap_.back(g, me);
      backAt_ = 0;
    }
    if (grounded) { hitThisFall_ = false; elytraOff_ = false; top_ = me.pos.y; }
    top_ = std::max(top_, me.pos.y);
    // What the smash damage is made of. A hit ends the fall for the server, so the next one counts from there.
    const float fall = grounded ? 0.f : hitThisFall_ ? std::min(me.fallDistance, top_ - me.pos.y) : me.fallDistance;

    const EntityInfo* t = chained(m, g, s);
    if (backAt_) return;
    const bool again = chain_ != 0;
    if (again && !t) return; // out of range for a moment
    if (!again && grounded) { // the dive is over without a hit
      normalReach(g);
      swap_.back(g, me);
      reset();
      return;
    }
    if (invq::originalSlot() < 0) swap_.prevSlot = -1; // the hold ran out, the slot is back
    if (stage_ == 4 && step_.elapsed(5000)) stage_ = 0; // the shield works again by now
    const bool dropping = !grounded && me.velocity.y < 0.f;
    if (!again && !dropping) return;
    if (bestMace(m, s, nullptr, fall) < 0) { if (again) finish(m, g, me); return; }
    if (!t) t = below(s, m.fval("auto-mace-horizontal-target-dist"));
    if (!t) return;
    const float gap = std::max(0.f, eyeToBox(s, *t) - reach(m));
    const float ticks = gap / std::max(0.1f, -me.velocity.y);

    if (dropping && m.bval("auto-mace-takeoff-elytra") && !elytraOff_ && isId(me.gear.armor[1], "elytra") && gap < 12.f) {
      g.clickSlot(6, 0, "QUICK_MOVE"); // chest slot
      elytraOff_ = true;
    }
    const float minFall = again ? kSmash : std::max(kSmash, m.fval("auto-mace-min-fall-distance"));
    const bool smash = dropping && fall >= minFall;
    // Too low for a smash: on the ground, or in a plain jump. Higher up the smash is worth the wait.
    const bool low = again && !smash && (grounded || (dropping && top_ - t->pos.y < kSmash));
    if (!again && !smash) return;

    // Item in hand shortly before the first hit, not for the whole dive. After it the mace stays out.
    const bool trigger = m.bval("auto-mace-trigger");
    const bool shield = atk::shieldUp(*t);
    const bool canHit = smash || (low && m.bval("auto-mace-ground-hits") && gap <= 0.f);
    const bool stun = canHit && (stage_ == 1 || wantsStun(m, s, *t, fall));
    const float axeTicks = stun ? m.fval("auto-mace-axe-hold-delay") : 0.f;
    // Without Silent Aim a hit needs the target under the crosshair: turn there for the hit, not longer.
    if (trigger && m.bval("auto-mace-aim-help") && !m.bval("auto-mace-silent-aim") && viewAngle(s, *t) <= 100.f &&
        ((smash && ticks <= 7.f + axeTicks) || (low && canHit && me.attackStrength > 0.7f))) {
      aimAt_ = t->handle;
      aimUntil_ = nowMs() + 100;
    }
    if (!again && ticks > (trigger ? 3.f : 8.f) + axeTicks) return;

    if (stun) {
      if (!swap_.swapTo(g, me, "_axe", kHoldMs)) return; // switch pending
      if (stage_ == 0) { stage_ = 1; step_.reset(); }
      if (shield) {
        if (!step_.elapsed((uint64_t)(axeTicks * 50.f)) || !atk::mayAttack(50) || !strike(m, g, s, *t)) return;
        atk::claimShield(t->handle);
      }
      stage_ = 4; // shield down (or lowered by itself): mace, in the same tick if it can be
      seenAttack_ = combat().attackAtMs;
    }
    // Another mace would empty the attack charge, so a plain hit takes the one in hand.
    const bool inHand = isId(me.hotbar[std::clamp(me.hotbarIndex, 0, 8)].itemName, "mace");
    const int slot = again && !dropping && inHand ? me.hotbarIndex : bestMace(m, s, t, smash ? fall + gap : fall);
    if (swap_.prevSlot < 0) { // the mace comes out now
      swap_.prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : me.hotbarIndex;
      seenAttack_ = combat().attackAtMs;
    }
    if (!invq::hold(g, me, slot, kHoldMs, this)) return;
    if (m.bval("auto-mace-expand-hitbox")) {
      g.setReach(3.f + m.fval("auto-mace-hitbox-expansion"));
      expanded_ = true;
    }
    if (trigger) {
      if (!canHit || !atk::mayAttack(50)) return;
      if (!smash && (!inHand || stun || atk::shieldUp(*t) || me.usingItem || me.attackStrength < 0.95f || t->hurtTime > 0)) return;
      // Right after a hit the game only counts damage above the last one: a shorter fall would be wasted.
      if (smash && again && t->hurtTime > 0 && fall <= lastFall_) return;
      if (!strike(m, g, s, *t)) {
        // A long fall passes the target within a tick or two: frame() looks again until the next one.
        if (smash && !m.bval("auto-mace-silent-aim") && !atk::shieldUp(*t)) { readyAt_ = t->handle; readyUntil_ = nowMs() + 55; readyFall_ = fall; }
        return;
      }
    } else if (combat().attackAtMs == seenAttack_) {
      return;
    }
    landed(m, g, me, t->handle, smash ? fall : 0.f);
  }
  // Our hit went out.
  void landed(Module& m, Game& g, const PlayerInfo& me, uint64_t handle, float fall) {
    readyAt_ = 0;
    seenAttack_ = combat().attackAtMs;
    hitThisFall_ = true;
    top_ = me.pos.y;
    lastFall_ = fall;
    stage_ = 0;
    roll_ = -1.f;
    chain_ = handle;
    nearAt_ = nowMs();
    if (!m.bval("auto-mace-keep-macing")) finish(m, g, me);
  }

  float reach(Module& m) const {
    return reachLimit() + (m.bval("auto-mace-expand-hitbox") ? m.fval("auto-mace-hitbox-expansion") : 0.f);
  }
  // As the game measures it: from the eye to the nearest point of the hitbox.
  static float eyeToBox(const GameSnapshot& s, const EntityInfo& t) {
    const Box3 b = entBox(t, 0.f);
    const Vec3 e = s.self.eye;
    return e.distTo(Vec3(std::clamp(e.x, b.mn.x, b.mx.x), std::clamp(e.y, b.mn.y, b.mx.y), std::clamp(e.z, b.mn.z, b.mx.z)));
  }
  // The one we are falling onto: the shared combat target if it is under us, else the closest one sideways.
  static const EntityInfo* below(const GameSnapshot& s, float maxSide) {
    const EntityInfo* shared = tgt::primary(s);
    const EntityInfo* best = nullptr;
    float side = maxSide;
    for (const EntityInfo* e : allOf(s, EntKind::Player, 64.f)) {
      const float d = horizDist(s.self.pos, e->pos);
      if (d > maxSide || e->pos.y > s.self.eye.y) continue;
      if (shared && e->handle == shared->handle) return e;
      if (d <= side) { side = d; best = e; }
    }
    return best;
  }
  // Breach Check: the mace that hurts this target most from this height. Off: the first one.
  static int bestMace(Module& m, const GameSnapshot& s, const EntityInfo* t, float fall) {
    int best = -1;
    float most = -1.f;
    for (int i = 0; i < 9; i++) {
      const ItemStackInfo& it = s.self.hotbar[i];
      if (it.empty || !isId(it.itemName, "mace")) continue;
      if (!t || !m.bval("auto-mace-breach-check")) return i;
      const float d = hearts::maceDamage(fall, it.density, it.breach, t->armor, t->toughness);
      if (d > most) { most = d; best = i; }
    }
    return best;
  }
  // The axe is only worth a swing against a raised shield.
  bool wantsStun(Module& m, const GameSnapshot& s, const EntityInfo& t, float fall) {
    if (stage_ == 4 || !m.bval("auto-mace-stun-slam") || fall < m.fval("auto-mace-stun-min-fall")) return false;
    if (!atk::shieldUp(t) || atk::shieldClaimed(t.handle) || hotbarFind(s.self, "_axe") < 0) return false;
    if (m.enumVal("auto-mace-stun-slam-mode") == "Hold Key") {
      const int key = m.kval("auto-mace-stun-slam-bind");
      if (key) return client().keyDown(key); // no key set: always, not never
    }
    if (roll_ < 0.f) roll_ = rng().next01() * 100.f;
    float chance = m.fval("auto-mace-chance");
    if (m.bval("auto-mace-scale-with-fall")) chance *= 0.5f + fall / 20.f;
    return roll_ < chance || chance >= 100.f;
  }
  // Hit t only when it can really be hit: under the crosshair, or (Silent Aim) inside Max Yaw, and in
  // reach. The camera is put back right after a silent hit.
  bool strike(Module& m, Game& g, const GameSnapshot& s, const EntityInfo& t) {
    if (eyeToBox(s, t) > reach(m)) return false;
    float yaw = 0, pitch = 0;
    const bool silent = g.crosshairEntity() != t.handle;
    if (silent) {
      if (!m.bval("auto-mace-silent-aim")) return false;
      anglesTo(s.self.eye, aimPoint(s, t, true), yaw, pitch);
      if (std::abs(wrapDegrees(yaw - s.self.yaw)) > m.fval("auto-mace-max-yaw")) return false;
      rot::snap(yaw, pitch);
    }
    g.attack(t.handle);
    registerAttack(t.handle);
    if (silent) rot::snap(s.self.yaw, s.self.pitch);
    return true;
  }
};
REGISTER_BEHAVIOR(AutoMaceB, "auto-mace");
} // namespace

// ============================================================ Breach Swap
namespace {
// The hit itself goes out with the mace in hand, then your slot comes back. The server
// reads Breach off the held item, so a swap after the hit would change nothing.
struct BreachSwapB : Behavior {
  static int breachSlot(const PlayerInfo& p) {
    int best = -1;
    for (int i = 0; i < 9; i++)
      if (!p.hotbar[i].empty && p.hotbar[i].breach > 0 && (best < 0 || p.hotbar[i].breach > p.hotbar[best].breach)) best = i;
    return best;
  }
  // 1 = the hit was sent with the mace, 0 = not ours
  int takeHit(Module& m, Game& g, const GameSnapshot& s, const EntityInfo& t) override {
    if (t.kind != EntKind::Player || atk::shieldUp(t)) return 0; // a raised shield is for the axe modules
    int slot = breachSlot(s.self);
    if (slot < 0 || slot == s.self.hotbarIndex || invq::originalSlot() >= 0) return 0; // none, already held, or a swap is running
    if (rng().next01() * 100.f > m.fval("breach-swap-chance")) return 0;
    g.swapAttack(t.handle, slot, true);
    return 1;
  }
  void onMouseButton(Module& m, int button, bool down, const GameSnapshot& s) override {
    if (!m.enabled.load() || button != 0 || !down || !s.inGame || s.onScreen || client().gameplayPaused()) return;
    Game* g = client().game();
    uint64_t h = g ? g->crosshairEntity() : 0;
    const EntityInfo* t = h ? byHandle(s, h) : nullptr;
    if (!t || !atk::mayAttack() || !takeHit(m, *g, s, *t)) return;
    registerAttack(h);
    client().swallowClick(); // this was the click's hit
  }
};
REGISTER_BEHAVIOR(BreachSwapB, "breach-swap");
} // namespace

// ============================================================ Auto Re Mace
namespace {
struct AutoReMaceB : Behavior {
  uint64_t lastMaceHit_ = 0;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    const CombatShared& c = combat();
    if (holdingLike(s.self, "mace") && c.attackAtMs != lastMaceHit_)
      lastMaceHit_ = c.attackAtMs; // fresh mace contact: start re-aiming the dive
    if (s.self.onGround) return;
    if (nowMs() - lastMaceHit_ > 4000) return;
    const EntityInfo* t = playerTarget(s, 25.f);
    if (!t) return;
    // aim above them so the elytra dive re-closes
    float yaw, pitch;
    anglesTo(s.self.eye, aimPoint(s, *t, true), yaw, pitch);
    pitch -= m.fval("auto-re-mace-above-them");
    pitch = std::max(-90.f, std::min(90.f, pitch));
    // reference: the re-dive needs the glide -- Auto Elytra is switched on for it
    if (Module* ae = client().mm().byId("auto-elytra")) if (!ae->enabled.load()) client().setModuleEnabled(ae, true);
    // smoothed through the rotation manager (agent modes step it game-side from the
    // live rotation, so it no longer fights the mouse with stale absolute writes)
    float speed = 1.f + m.fval("auto-re-mace-rotation-smoothing") * 6.f;
    rot::look(yaw, pitch, rot::Prio::Combat, speed, speed);
  }
};
REGISTER_BEHAVIOR(AutoReMaceB, "auto-re-mace");
} // namespace

// ============================================================ Mace Pot
namespace {
struct MacePotB : Behavior {
  Timer step_;
  Swapper swap_;
  uint64_t thrownAt_[2] = {}; // speed, strength
  static constexpr uint64_t kLastsMs = 90000; // the shortest splash potion of the two
  void onEnable(Module&) override { thrownAt_[0] = thrownAt_[1] = 0; }
  void onDisable(Module&) override { if (Game* g = client().game()) swap_.back(*g, client().snap().self); }
  // hotbar slot of a splash potion of that kind, by its shown name (English, German)
  static int find(const PlayerInfo& p, int kind) {
    for (int i = 0; i < 9; i++) {
      const ItemStackInfo& it = p.hotbar[i];
      if (it.empty || !contains(lower(it.itemName), "splash_potion")) continue; // a drinkable one is not thrown
      std::string dn = lower(it.display);
      if (kind == 0 ? contains(dn, "speed") || contains(dn, "swift") || contains(dn, "schnelligkeit")
                    : contains(dn, "strength") || contains(dn, "rke")) return i;
    }
    return -1;
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (s.self.health <= 0.f) thrownAt_[0] = thrownAt_[1] = 0; // the effects are gone
    int slot = -1, kind = 0;
    for (; kind < 2; kind++)
      if ((!thrownAt_[kind] || nowMs() - thrownAt_[kind] >= kLastsMs) && (slot = find(s.self, kind)) >= 0) break;
    // pot while diving on a target (self-buff before the smash lands)
    bool dive = !s.self.onGround && s.self.velocity.y <= -0.1f && playerTarget(s, 12.f);
    if (slot < 0 || !dive) { // done, or nothing to throw: back to the weapon
      swap_.back(g, s.self);
      if (slot < 0 && (thrownAt_[0] || thrownAt_[1]) && m.bval("mace-pot-auto-disable")) client().setModuleEnabled(&m, false);
      return;
    }
    if (!step_.elapsed((uint64_t)m.fval("mace-pot-delay"))) return;
    if (slot != s.self.hotbarIndex || swap_.prevSlot >= 0) {
      if (swap_.prevSlot < 0) swap_.prevSlot = invq::originalSlot() >= 0 ? invq::originalSlot() : s.self.hotbarIndex;
      if (!invq::hold(g, s.self, slot, 2000, this)) return; // switch pending: retry next tick
    }
    rot::snap(s.self.yaw, m.fval("mace-pot-pitch")); // throw at our own feet while falling
    g.useItem();
    rot::snap(s.self.yaw, s.self.pitch);
    thrownAt_[kind] = nowMs();
    step_.reset();
  }
};
REGISTER_BEHAVIOR(MacePotB, "mace-pot");
} // namespace

// ============================================================ Mace Prediction
namespace {
struct MacePredictionB : Behavior {
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !s.inGame) return;
    const EntityInfo* t = playerTarget(s, 30.f);
    if (!t) return;
    std::string mode = m.enumVal("mace-prediction-mode");
    uint32_t boxCol = m.cval("mace-prediction-air-landing-color");
    float alpha = m.fval("mace-prediction-circle-alpha");
    Vec3 landing = t->pos;
    if (m.bval("mace-prediction-predict-air-path") && !t->onGround) {
      Vec3 p = t->pos, v = t->pos - t->prevPos;
      int maxT = (int)m.fval("mace-prediction-max-air-pred-ticks");
      std::vector<Vec3> pts;
      pts.push_back(p);
      for (int i = 0; i < maxT; i++) {
        v = Vec3(v.x * 0.91f, (v.y - 0.08f) * 0.98f, v.z * 0.91f); // a falling player: gravity, then drag
        p = p + v;
        pts.push_back(p);
        if (Game* g = client().game(); g && g->blockAt(Vec3(p.x, p.y - 0.1f, p.z))) break;
      }
      landing = pts.back();
      for (size_t i = 1; i < pts.size(); i++) {
        Vec2 a, b;
        if (w2s(s, pts[i - 1], a) && w2s(s, pts[i], b))
          dl.line(a, b, m.cval("mace-prediction-air-path-color"), 1.5f);
      }
      // landing marker: Box / Outline / Both
      Box3 b{Vec3(landing.x - .4f, landing.y, landing.z - .4f),
             Vec3(landing.x + .4f, landing.y + 1.8f, landing.z + .4f)};
      if (mode == "Box" || mode == "Both") drawBox3D(dl, s, b, boxCol, 1.5f);
      if (mode == "Outline" || mode == "Both") drawBox3D(dl, s, b, boxCol, 1.f);
    }
    if (m.bval("mace-prediction-predict-ground-path") && t->onGround) {
      Vec3 v = t->pos - t->prevPos;
      Vec3 p = t->pos;
      Vec2 a, b;
      if (w2s(s, p, a)) {
        for (int i = 0; i < (int)m.fval("mace-prediction-ground-pred-ticks"); i++) {
          p = p + v;
          if (w2s(s, p, b)) {
            dl.line(a, b, m.cval("mace-prediction-ground-path-color"), 1.5f);
            a = b;
          }
        }
      }
    }
    if (m.bval("mace-prediction-range-circles")) {
      uint32_t inner = withAlpha(m.cval("mace-prediction-circle-inner") & 0xFFFFFF, alpha);
      uint32_t outer = withAlpha(m.cval("mace-prediction-circle-outer") & 0xFFFFFF, alpha);
      drawRing3D(dl, s, Vec3(t->pos.x, t->pos.y + 0.05f, t->pos.z), 3.f, inner, 1.5f);
      drawRing3D(dl, s, Vec3(landing.x, landing.y + 0.05f, landing.z), 3.f, outer, 1.5f);
    }
  }
};
REGISTER_BEHAVIOR(MacePredictionB, "mace-prediction");
} // namespace

// ============================================================ Spear Mace Double Tap
namespace {
struct SpearMaceDoubleTapB : Behavior {
  FallTracker fall_;
  Timer step_;
  int stage_ = 0; // 0 idle, 1 spear hit done, 2 done
  void onEnable(Module&) override { stage_ = 0; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    float fall = fall_.update(s.self);
    if (s.self.onGround) { stage_ = 0; return; }
    if (fall < m.fval("spear-mace-double-tap-trigger-fall-distance")) return;
    const EntityInfo* t = playerTarget(s, 4.f);
    if (!t) return;
    if (stage_ == 0) {
      if (holdingLike(s.self, "spear") || hotbarFind(s.self, "spear") >= 0) {
        Swapper sw;
        if (!atk::mayAttack(50)) return; // shared swing gate: retry next tick
        if (sw.swapTo(g, s.self, "spear") || holdingLike(s.self, "spear")) {
          g.attack(t->handle);
          registerAttack(t->handle);
          stage_ = 1;
          step_.reset();
        }
      }
    } else if (stage_ == 1 && step_.elapsed(60)) {
      if (!atk::mayAttack(50)) return; // shared swing gate: retry next tick
      Swapper sw;
      if (sw.swapTo(g, s.self, "mace") || holdingLike(s.self, "mace")) {
        g.attack(t->handle);
        registerAttack(t->handle);
        stage_ = 2;
      }
    }
  }
};
REGISTER_BEHAVIOR(SpearMaceDoubleTapB, "spear-mace-double-tap");
} // namespace

// ============================================================ Shield Drain
namespace {
struct ShieldDrainB : Behavior {
  FallTracker fall_;
  Swapper swap_;
  void onDisable(Module& m) override {
    if (Game* g = client().game()) swap_.finish(*g, client().snap().self, m.bval("shield-drain-silent"));
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    float fall = fall_.update(s.self);
    const EntityInfo* t = playerTarget(s, m.fval("shield-drain-max-range"));
    bool target = t && atk::shieldUp(*t) && horizDist(s.self.pos, t->pos) <= m.fval("shield-drain-horizontal-target-dist");
    if (m.bval("shield-drain-only-on-crosshair") && t)
      target = target && g.crosshairEntity() == t->handle;
    if (!target) { // target stopped shielding: Silent goes back to your slot, else the mace stays out
      swap_.finish(g, s.self, m.bval("shield-drain-silent"));
      return;
    }
    if (m.bval("shield-drain-pause-on-ground") && s.self.onGround) return;
    if (m.fval("shield-drain-min-fall-distance") > 0.f && fall < m.fval("shield-drain-min-fall-distance")) return;
    bool mace = holdingLike(s.self, "mace");
    if (m.bval("shield-drain-auto-swap") && (!mace || swap_.prevSlot >= 0)) mace = swap_.swapTo(g, s.self, "mace"); // renews the hold
    if (m.bval("shield-drain-require-mace") && !mace) return;
    if (!atk::mayAttack(50)) return; // shared swing gate (the burst itself is one module's tick)
    int clicks = (int)m.fval("shield-drain-clicks-per-tick");
    for (int i = 0; i < clicks; i++) g.attack(t->handle);
    registerAttack(t->handle);
  }
};
REGISTER_BEHAVIOR(ShieldDrainB, "shield-drain");
} // namespace

// ============================================================ Wind Charge Aura
namespace {
struct WindChargeAuraB : Behavior {
  Timer step_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (m.bval("wind-charge-aura-in-air-only") && s.self.onGround) return;
    float reach = m.fval("wind-charge-aura-reach");
    for (auto& e : s.entities) {
      if (e.dead || !contains(lower(e.typeName), "wind_charge")) continue;
      float d = s.self.eye.distTo(effPos(s, e));
      if (d > reach + e.size.x * 0.5f) continue;
      Vec3 p = Vec3(e.pos.x, e.pos.y + e.size.y * 0.5f, e.pos.z);
      float yaw, pitch;
      anglesTo(s.self.eye, p, yaw, pitch);
      float dyaw = wrapDegrees(yaw - s.self.yaw);
      if (std::abs(dyaw) > m.fval("wind-charge-aura-max-yaw"))
        yaw = s.self.yaw + m.fval("wind-charge-aura-max-yaw") * (dyaw > 0 ? 1.f : -1.f);
      if (m.bval("wind-charge-aura-humanized-aim")) {
        float j = 2.f / std::max(1.f, d);
        yaw += (float)rng().range(-j, j);
        pitch = std::max(-89.9f, std::min(89.9f, pitch + (float)rng().range(-j, j)));
      }
      if (!atk::mayAttack()) return; // shared swing gate: retry next tick
      rot::snap(yaw, pitch);
      g.attack(e.handle);
      registerAttack(e.handle);
      rot::snap(s.self.yaw, s.self.pitch); // aimed for the hit only, like Kill Aura
      break; // one charge per tick
    }
  }
};
REGISTER_BEHAVIOR(WindChargeAuraB, "wind-charge-aura");
} // namespace

// ============================================================ Elytra Wind Charge
namespace {
struct ElytraWindChargeB : Behavior {
  Timer cool_;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (s.self.onGround || s.self.velocity.y > -0.6f) return;
    if (!cool_.elapsed(500)) return;
    // near the ground? scan a few blocks below the feet
    bool nearGround = false;
    for (int k = 1; k <= 4 && !nearGround; k++)
      nearGround = g.blockAt(Vec3(s.self.pos.x, s.self.pos.y - (float)k, s.self.pos.z));
    if (!nearGround) return;
    if (!holdingLike(s.self, "wind_charge")) return; // charge must already be in hand
    rot::snap(s.self.yaw, 85.f); // straight-ish down
    g.useItem();
    rot::snap(s.self.yaw, s.self.pitch);
    cool_.reset();
  }
};
REGISTER_BEHAVIOR(ElytraWindChargeB, "elytra-wind-charge");
} // namespace

// ============================================================ Auto Pearl Catch
namespace {
struct AutoPearlCatchB : Behavior {
  Timer step_;
  Swapper pearl_, wc_;
  int stage_ = 0; // 0 pearl throw, 1 wait, 2 wind charge, 3 done
  void onEnable(Module&) override { stage_ = 0; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    bool legit = m.bval("auto-pearl-catch-legit-rotate");
    float smooth = m.fval("auto-pearl-catch-smoothing");
    auto lookUp = [&](float pitchTarget) {
      if (legit) {
        float t01 = std::max(0.f, std::min(1.f, smooth * 0.25f));
        float np = smoothAngle(s.self.pitch, pitchTarget, t01);
        rot::write(s.self.yaw, np, rot::Prio::Combat); // our curve stands; the manager arbitrates
        return std::abs(pitchTarget - s.self.pitch) < 3.f; // reached the angle
      }
      rot::snap(s.self.yaw, pitchTarget);
      return true;
    };
    if (stage_ == 0) {
      if (hotbarFind(s.self, "pearl") < 0 && !holdingLike(s.self, "pearl")) { m.setEnabled(false); return; }
      if (!pearl_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) return; // switch pending: retry
      if (lookUp(-90.f)) {
        g.useItem();
        if (!legit) rot::snap(s.self.yaw, s.self.pitch); // the camera never moved
        stage_ = 1;
        step_.reset();
      }
    } else if (stage_ == 1) {
      bool moving = s.self.velocity.length() > 0.1f;
      uint64_t delay = (uint64_t)(moving ? m.fval("auto-pearl-catch-moving-delay")
                                         : m.fval("auto-pearl-catch-wind-charge-delay"));
      if (step_.elapsed(delay)) {
        if (hotbarFind(s.self, "wind_charge") < 0 && !holdingLike(s.self, "wind_charge")) {
          pearl_.back(g, s.self);
          m.setEnabled(false);
          return;
        }
        if (!wc_.swapTo(g, s.self, "wind_charge") && !holdingLike(s.self, "wind_charge")) return; // retry
        stage_ = 2;
      }
    } else if (stage_ == 2) {
      if (lookUp(-90.f)) {
        g.useItem();
        stage_ = 3;
        wc_.back(g, s.self);
        pearl_.back(g, s.self);
        rot::snap(s.self.yaw, legit ? 0.f : s.self.pitch); // legit: park the camera level again
        m.setEnabled(false);
      }
    }
  }
};
REGISTER_BEHAVIOR(AutoPearlCatchB, "auto-pearl-catch");
} // namespace

// ============================================================ Diagonal Pearl Catch
namespace {
struct DiagonalPearlCatchB : Behavior {
  Timer step_;
  Swapper pearl_, wc_;
  int stage_ = 0;
  // The angle at which a wind charge thrown now meets our pearl in the air. The charge flies
  // straight at 1.5 blocks a tick, the pearl falls and slows down. false = not in the next 3 s.
  static bool intercept(const GameSnapshot& s, float& yaw, float& pitch) {
    const EntityInfo* pearl = nullptr;
    for (auto& e : s.entities)
      if (contains(e.typeName, "ender_pearl") && !e.dead && e.ageTicks < 20 && (!pearl || distTo(s, e) < distTo(s, *pearl))) pearl = &e;
    if (!pearl) return false;
    Vec3 p = pearl->pos, v = p - pearl->prevPos;
    float best = 1.f;
    for (int t = 1; t <= 60; t++) {
      v.y -= .03f; v = v * .99f; p = p + v;
      float miss = std::abs(p.distTo(s.self.eye) - 1.5f * t);
      if (miss < best) { best = miss; anglesTo(s.self.eye, p, yaw, pitch); }
    }
    return best < 1.f;
  }
  void onEnable(Module&) override { stage_ = 0; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    bool silent = m.bval("diagonal-pearl-catch-silent-aim");
    if (stage_ == 0) {
      if (hotbarFind(s.self, "pearl") < 0 && !holdingLike(s.self, "pearl")) { m.setEnabled(false); return; }
      if (!pearl_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) return; // switch pending: retry
      rot::snap(s.self.yaw, -45.f);
      g.useItem(); // diagonal pearl
      if (silent) rot::snap(s.self.yaw, s.self.pitch);
      stage_ = 1;
      step_.reset();
    } else if (stage_ == 1 && step_.elapsed((uint64_t)m.fval("diagonal-pearl-catch-wind-charge-delay"))) {
      if (!wc_.swapTo(g, s.self, "wind_charge") && !holdingLike(s.self, "wind_charge")) {
        pearl_.back(g, s.self);
        m.setEnabled(false);
        return;
      }
      // direction must land before the use, so this is a snap in both modes
      // (legit only changes whether the camera interpolates the visible turn).
      float yaw = s.self.yaw, pitch = -45.f;
      if (m.enumVal("diagonal-pearl-catch-mode") == "Trajectory") intercept(s, yaw, pitch);
      float cap = m.fval("diagonal-pearl-catch-max-yaw-delta");
      yaw = s.self.yaw + std::clamp(wrapDegrees(yaw - s.self.yaw), -cap, cap);
      rot::snap(yaw, pitch);
      g.useItem();
      if (silent) rot::snap(s.self.yaw, s.self.pitch);
      wc_.back(g, s.self);
      pearl_.back(g, s.self);
      m.setEnabled(false);
    }
  }
};
REGISTER_BEHAVIOR(DiagonalPearlCatchB, "diagonal-pearl-catch");
} // namespace

// ============================================================ Fast Pearl Catch
namespace {
struct FastPearlCatchB : Behavior {
  Swapper swap_;
  bool thrown_ = false; // the pearl is out, the charge comes next
  void onEnable(Module&) override { thrown_ = false; }
  // Legit Rotate: turn the real camera there, true once it looks that way. Else a snap.
  static bool lookUp(Module& m, const GameSnapshot& s, float pitch) {
    if (!m.bval("fast-pearl-catch-legit-rotate")) { rot::snap(s.self.yaw, pitch); return true; }
    if (std::abs(pitch - s.self.pitch) < 2.f) return true;
    float t01 = std::clamp(m.fval("fast-pearl-catch-smoothing") * .5f, .05f, 1.f);
    rot::write(s.self.yaw, smoothAngle(s.self.pitch, pitch, t01), rot::Prio::Combat);
    return false;
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    bool offhand = m.enumVal("fast-pearl-catch-mode") == "Offhand";
    bool mainhandLastPearl = holdingLike(s.self, "pearl") && s.self.hotbar[s.self.hotbarIndex].count <= 1;
    if (offhand && !s.self.offhand.empty && contains(lower(s.self.offhand.itemName), "wind_charge") &&
        mainhandLastPearl) {
      // single pearl in mainhand, wind charge in offhand: after the pearl leaves,
      // the mainhand is empty so the next use comes from the offhand — no swap at all
      rot::snap(s.self.yaw, -m.fval("fast-pearl-catch-offhand-pearl-angle"));
      g.useItem();
      rot::snap(s.self.yaw, -m.fval("fast-pearl-catch-offhand-wind-charge-angle"));
      g.useItem();
      rot::snap(s.self.yaw, s.self.pitch); // the camera never moved
      m.setEnabled(false);
      return;
    }
    // a rate-limited switch retries next tick; only a genuinely missing item
    // disables the module.
    const bool legit = m.bval("fast-pearl-catch-legit-rotate");
    if (!thrown_) {
      if (hotbarFind(s.self, "pearl") < 0 && !holdingLike(s.self, "pearl")) { m.setEnabled(false); return; }
      if (!swap_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) return; // switch pending: retry
      if (!lookUp(m, s, -m.fval("fast-pearl-catch-pearl-angle"))) return; // still turning
      g.useItem();
      if (!legit) rot::snap(s.self.yaw, s.self.pitch); // the camera never moved
      thrown_ = true;
    }
    if (hotbarFind(s.self, "wind_charge") < 0 && !holdingLike(s.self, "wind_charge")) { m.setEnabled(false); return; }
    if (!swap_.swapTo(g, s.self, "wind_charge") && !holdingLike(s.self, "wind_charge")) return; // retry
    if (!lookUp(m, s, -m.fval("fast-pearl-catch-wind-charge-angle"))) return;
    g.useItem(); // back-to-back: no delay between the two throws
    if (!legit) rot::snap(s.self.yaw, s.self.pitch);
    swap_.finish(g, s.self, m.bval("fast-pearl-catch-swap-back"));
    m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(FastPearlCatchB, "fast-pearl-catch");
} // namespace

// ============================================================ Key Wind Charge
namespace {
struct KeyWindChargeB : Behavior {
  Timer step_;
  Swapper swap_;
  void onEnable(Module&) override { step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "key-wind-charge-delay"))) return;
    bool silent = m.enumVal("key-wind-charge-mode") == "Silent";
    bool hotbar = hotbarFind(s.self, "wind_charge") >= 0 || holdingLike(s.self, "wind_charge");
    int inv = silent && !hotbar && !s.onScreen ? invFind(s.self, "wind_charge") : -1; // Silent also takes one out of the inventory
    if (inv >= 0) {
      g.clickSlot(inv, s.self.hotbarIndex, "SWAP");
    } else if (!hotbar) {
      m.setEnabled(false);
      return;
    } else if (!swap_.swapTo(g, s.self, "wind_charge") && !holdingLike(s.self, "wind_charge")) return; // retry
    rot::snap(s.self.yaw, 80.f); // at the feet
    g.useItem();
    if (silent) rot::snap(s.self.yaw, s.self.pitch); // the camera never moved
    if (inv >= 0) g.clickSlot(inv, s.self.hotbarIndex, "SWAP");
    else swap_.back(g, s.self);
    m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(KeyWindChargeB, "key-wind-charge");
} // namespace

// ============================================================ Pearl Wind Charge
namespace {
// Reference PearlWindCharge: throw a pearl where you look; when it lands (the
// server teleports us -- seen here as a sudden position jump) throw a wind
// charge straight down, silently (camera put back the same frame), then jump.
struct PearlWindChargeB : Behavior {
  Timer track_;
  Swapper swap_;
  uint64_t pearlHandle_ = 0;
  bool pearlSeen_ = false;
  Vec3 lastPos_;
  int stage_ = 0; // 0 throw pearl, 1 wait for the landing
  void onEnable(Module&) override { stage_ = 0; pearlHandle_ = 0; pearlSeen_ = false; landed_ = false; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (stage_ == 0) {
      if (!holdingLike(s.self, "pearl")) {
        if (!m.bval("pearl-wind-charge-auto-swap") || hotbarFind(s.self, "pearl") < 0) { m.setEnabled(false); return; }
        swap_.swapTo(g, s.self, "pearl");
        return; // throw once the switch has landed
      }
      g.useItem(); // pearl, wherever you are looking
      stage_ = 1;
      track_.reset();
      lastPos_ = s.self.pos;
      return;
    }
    // ---- stage 1: landed = teleported (reference PlayerPositionLookS2CPacket),
    // or the pearl we watched has vanished (a very short throw)
    bool teleported = s.self.pos.distTo(lastPos_) > 2.f;
    lastPos_ = s.self.pos;
    if (!pearlHandle_) {
      for (auto& e : s.entities) {
        if (e.dead || e.kind != EntKind::Projectile || !contains(lower(e.typeName), "pearl")) continue;
        if (e.pos.distTo(s.self.eye) < 6.f) { pearlHandle_ = e.handle; pearlSeen_ = true; break; }
      }
    }
    bool vanished = false;
    if (pearlSeen_) {
      vanished = true;
      for (auto& e : s.entities)
        if (e.handle == pearlHandle_ && !e.dead) { vanished = false; break; }
    }
    if (!teleported && !vanished && !landed_) {
      if (track_.elapsed(10000)) m.setEnabled(false); // never landed: give up
      return;
    }
    // reference: always switches to the wind charge (hotbar), whatever Auto Swap says
    if (!holdingLike(s.self, "wind_charge")) {
      if (hotbarFind(s.self, "wind_charge") < 0) { m.setEnabled(false); return; }
      swap_.swapTo(g, s.self, "wind_charge");
      lastPos_ = s.self.pos; // keep the landing: re-check next tick after the switch
      landed_ = true; // the landing stands while the switch lands
      return;
    }
    rot::snap(s.self.yaw, 90.f);
    g.useItem(); // wind charge straight down
    rot::snap(s.self.yaw, s.self.pitch); // silent: the camera never moved
    if (m.bval("pearl-wind-charge-jump") && s.self.onGround) g.jump();
    swap_.back(g, s.self);
    m.setEnabled(false);
  }
  bool landed_ = false;
};
REGISTER_BEHAVIOR(PearlWindChargeB, "pearl-wind-charge");
} // namespace

// ============================================================ Short Wind Charge
namespace {
struct ShortWindChargeB : Behavior {
  Timer step_;
  Swapper swap_;
  void onEnable(Module&) override { step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "short-wind-charge-min-delay"))) return;
    bool legit = m.enumVal("short-wind-charge-mode") == "Legit";
    if (hotbarFind(s.self, "wind_charge") < 0 && !holdingLike(s.self, "wind_charge")) {
      m.setEnabled(false);
      return;
    }
    float pitch = m.fval("short-wind-charge-pitch-1");
    if (legit && std::abs(pitch - s.self.pitch) > 2.f) { // turn the camera first, throw once it is there
      rot::snap(s.self.yaw, smoothAngle(s.self.pitch, pitch, std::min(1.f, m.fval("short-wind-charge-smoothing") * 0.5f)));
      return;
    }
    if (!swap_.swapTo(g, s.self, "wind_charge") && !holdingLike(s.self, "wind_charge")) return; // retry
    if (m.bval("short-wind-charge-auto-jump")) g.jump();
    rot::snap(s.self.yaw, pitch);
    g.useItem();
    if (!legit) rot::snap(s.self.yaw, s.self.pitch); // silent: the camera never moved
    swap_.finish(g, s.self, m.bval("short-wind-charge-switch-back"));
    m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(ShortWindChargeB, "short-wind-charge");
} // namespace

// ============================================================ Extended Reach
namespace {
struct ExtendedReachB : Behavior {
  uint64_t lastAttack_ = 0;
  bool active_ = false;
  bool set_ = false; // we changed the reach
  void onEnable(Module& m) override { active_ = rng().next01() * 100.f <= m.fval("extended-reach-chance"); }
  void onDisable(Module&) override {
    set_ = false;
    if (Game* g = client().game()) g->setReach(3.f);
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame) return;
    std::string held = lower(s.self.heldName);
    bool weapon = (m.bval("extended-reach-weapons-sword") && contains(held, "sword")) ||
                 (m.bval("extended-reach-weapons-axe") && contains(held, "_axe")) ||
                 (m.bval("extended-reach-weapons-mace") && contains(held, "mace"));
    if (!weapon) { // put away: back to normal
      if (set_) { g.setReach(3.f); set_ = false; }
      return;
    }
    const CombatShared& c = combat();
    if (c.attackAtMs != lastAttack_) { // re-roll the chance per hit
      lastAttack_ = c.attackAtMs;
      active_ = rng().next01() * 100.f <= m.fval("extended-reach-chance");
    }
    g.setReach(active_ ? 4.0f : 3.0f);
    set_ = true;
  }
};
REGISTER_BEHAVIOR(ExtendedReachB, "extended-reach");
} // namespace

// ============================================================ Instant Lunge
namespace {
// One-shot: a bind press lunges once (swapping the spear in if needed), swaps
// back after the delay, then turns itself off.
struct InstantLungeB : Behavior {
  Timer back_;
  Swapper swap_;
  enum Stage { Idle, Lunge, Back } stage_ = Idle;
  void onEnable(Module&) override { stage_ = Lunge; }
  void onDisable(Module&) override { stage_ = Idle; }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (stage_ == Lunge) {
      if (s.self.usingItem) return;
      if (s.self.food < 6) { client().setModuleEnabled(&m, false); return; } // reference: Lunge needs food >= 6
      if (holdingLike(s.self, "spear")) { // lunge with the spear already in hand
        g.piercingAttack(); // the jab is what triggers Lunge
        client().setModuleEnabled(&m, false);
        return;
      }
      if (hotbarFind(s.self, "spear") < 0 || !swap_.swapTo(g, s.self, "spear")) {
        client().setModuleEnabled(&m, false); // no spear: nothing to do
        return;
      }
      g.piercingAttack(); // the jab is what triggers Lunge
      stage_ = Back;
      back_.reset();
      return;
    }
    if (stage_ == Back && back_.elapsed(rangeMs(m, "instant-lunge-swap-back-delay"))) {
      swap_.finish(g, s.self, m.bval("instant-lunge-swap-back"));
      client().setModuleEnabled(&m, false);
    }
  }
};
REGISTER_BEHAVIOR(InstantLungeB, "instant-lunge");
} // namespace

// ============================================================ Spear Damage Indicator
namespace {
// While a spear is lowered (right click held) its hit grows with your speed toward where you
// look: what it would deal right now to a target that stands still, before armor.
struct SpearDamageIndicatorB : Behavior {
  float dmg_ = 0.f;
  void tick(Module& m, Game&, const GameSnapshot& s) override {
    if (!m.enabled.load() || !s.inGame) return;
    dmg_ = s.self.usingItem && holdingLike(s.self, "spear")
        ? hearts::spearDamage(s.self.heldName, (s.self.pos - s.self.prevPos).dot(mcLookDir(s.self.yaw, s.self.pitch))) : 0.f;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !s.inGame || dmg_ <= 0.f) return;
    char buf[48];
    snprintf(buf, sizeof(buf), "Spear %.1f", (double)dmg_);
    Vec2 ts = dl.textSize(buf, 15.f);
    dl.rectFilled(Vec2(s.windowW * 0.5f - ts.x * 0.5f - 8.f, s.windowH * 0.5f + 26.f),
                 Vec2(s.windowW * 0.5f + ts.x * 0.5f + 8.f, s.windowH * 0.5f + 26.f + ts.y + 6.f),
                 0x90111111, 6.f);
    dl.text(Vec2(s.windowW * 0.5f - ts.x * 0.5f, s.windowH * 0.5f + 29.f), buf, theme::accent(), 15.f);
  }
};
REGISTER_BEHAVIOR(SpearDamageIndicatorB, "spear-damage-indicator");
} // namespace

// ============================================================ Key Pearl
namespace {
struct KeyPearlB : Behavior {
  Timer step_;
  Swapper swap_;
  void onEnable(Module&) override { step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "key-pearl-delay"))) return;
    if (hotbarFind(s.self, "pearl") < 0) { m.setEnabled(false); return; }
    if (!swap_.swapTo(g, s.self, "pearl")) return; // another module just switched: next tick
    g.useItem(); // throw along the current view
    swap_.back(g, s.self);
    m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(KeyPearlB, "key-pearl");
} // namespace

// ============================================================ Short Pearl
namespace {
struct ShortPearlB : Behavior {
  Timer step_;
  Swapper swap_;
  void onEnable(Module&) override { step_.reset(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    if (!step_.elapsed(rangeMs(m, "short-pearl-min-delay"))) return;
    bool legit = m.enumVal("short-pearl-mode") == "Legit";
    if (hotbarFind(s.self, "pearl") < 0 && !holdingLike(s.self, "pearl")) {
      m.setEnabled(false);
      return;
    }
    float pitch = m.fval("short-pearl-pitch");
    if (legit && std::abs(pitch - s.self.pitch) > 2.f) { // turn first, throw once we look there
      float t01 = std::min(1.f, m.fval("short-pearl-smoothing") * 0.5f);
      rot::write(s.self.yaw, smoothAngle(s.self.pitch, pitch, t01), rot::Prio::Critical);
      return;
    }
    if (!swap_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) return; // retry
    if (!legit) aimAction(s.self.yaw, pitch);
    g.useItem();
    if (!legit) silentRestore(s);
    swap_.finish(g, s.self, m.bval("short-pearl-switch-back"));
    m.setEnabled(false);
  }
};
REGISTER_BEHAVIOR(ShortPearlB, "short-pearl");
} // namespace

// ============================================================ Auto Short Pearl
namespace {
struct AutoShortPearlB : Behavior {
  Timer step_;
  Swapper swap_;
  uint64_t lastHurt_ = 0, thrownAt_ = 0;
  bool armed_ = false;
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    const CombatShared& c = combat();
    if (c.lastHurtMs != lastHurt_) { // fresh knockback, but not from landing with our own pearl
      lastHurt_ = c.lastHurtMs;
      armed_ = nowMs() - thrownAt_ > 1000;
      step_.reset();
    }
    if (!armed_ || nowMs() - lastHurt_ > 600) return; // only right after a hit
    if (!step_.elapsed(rangeMs(m, "auto-short-pearl-delay"))) return;
    if (step_.elapsed(2000)) return; // window closed
    if (!swap_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) return;
    aimAction(s.self.yaw, 75.f); // at the feet
    g.useItem();
    silentRestore(s);
    swap_.back(g, s.self);
    armed_ = false; // one pearl per hit
    thrownAt_ = nowMs();
  }
};
REGISTER_BEHAVIOR(AutoShortPearlB, "auto-short-pearl");
} // namespace

// ============================================================ Pearl Follow
namespace {
struct PearlFollowB : Behavior {
  Timer delay_, swapBack_;
  Swapper swap_;
  uint64_t pearlHandle_ = 0;
  Vec3 theirLanding_ = Vec3(0, 1e9f, 0);
  int stage_ = 0; // 0 scan, 1 wait delay, 2 thrown (swap-back pending), 3 done
  std::unordered_map<uint64_t, uint64_t> thrower_; // pearl -> player nearest to it when we first saw it (0 = none, kUs = us)
  static constexpr uint64_t kUs = ~0ull; // handles are small numbers
  void onEnable(Module&) override { stage_ = 0; pearlHandle_ = 0; thrower_.clear(); }
  void onDisable(Module&) override { if (Game* g = client().game()) swap_.back(*g, client().snap().self); }
  void trackThrowers(const GameSnapshot& s) {
    std::unordered_map<uint64_t, uint64_t> keep;
    for (auto& e : s.entities) {
      if (e.dead || e.kind != EntKind::Projectile || !contains(lower(e.typeName), "pearl")) continue;
      auto it = thrower_.find(e.handle);
      if (it != thrower_.end()) { keep.insert(*it); continue; }
      float best = 6.f, mine = e.pos.distTo(s.self.eye); // a pearl flies up to 1.5 blocks a tick
      uint64_t who = 0;
      if (mine < best) { best = mine; who = kUs; }
      for (auto& p : s.entities)
        if (p.kind == EntKind::Player && !p.dead && e.pos.distTo(p.pos + Vec3(0, p.size.y * 0.85f, 0)) < best) {
          best = e.pos.distTo(p.pos + Vec3(0, p.size.y * 0.85f, 0));
          who = p.handle;
        }
      keep[e.handle] = who;
    }
    thrower_.swap(keep);
  }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!m.enabled.load()) return;
    if (!s.inGame || client().gameplayPaused()) return;
    trackThrowers(s);
    if (stage_ == 0 && m.bval("pearl-follow-only-on-ground") && !s.self.onGround) return;
    if (stage_ == 0) {
      // an enemy pearl in flight within the thrower range
      for (auto& e : s.entities) {
        if (e.dead || e.kind != EntKind::Projectile || !contains(lower(e.typeName), "pearl")) continue;
        if (e.pos.distTo(s.self.pos) > m.fval("pearl-follow-thrower-range")) continue;
        uint64_t by = thrower_[e.handle];
        if (by == kUs) continue; // our own
        const EntityInfo* thrower = by ? byHandle(s, by) : nullptr;
        if (thrower && !isEnemyOf(s, *thrower, false)) continue; // a friend's
        if (m.bval("pearl-follow-target-only") && !tgt::isTarget(s, by)) continue;
        Vec3 v = e.pos - e.prevPos; // per-tick pearl velocity
        Vec3 landing = simulatePearl(e.pos, v, 200);
        float dUs = landing.distTo(s.self.pos);
        if (dUs > m.fval("pearl-follow-landing-range")) continue;
        if (dUs < m.fval("pearl-follow-min-landing-distance")) continue;
        pearlHandle_ = e.handle;
        theirLanding_ = landing;
        stage_ = 1;
        delay_.reset();
        break;
      }
    } else if (stage_ == 1) {
      // still flying?
      bool flying = false;
      for (auto& e : s.entities)
        if (e.handle == pearlHandle_ && !e.dead) { flying = true; break; }
      if (!flying) { stage_ = 0; return; }
      if (!delay_.elapsed(rangeMs(m, "pearl-follow-delay"))) return;
      // search a throw angle whose simulated landing matches theirs
      float yaw, pitch;
      anglesTo(s.self.eye, theirLanding_, yaw, pitch);
      float bestErr = 1e9f, bestPitch = -40.f;
      for (float p = 40.f; p >= -80.f; p -= 1.f) {
        Vec3 v0 = mcLookDir(yaw, p) * 1.5f;
        Vec3 landing = simulatePearl(s.self.eye, v0, 200);
        float err = landing.distTo(theirLanding_);
        if (err < bestErr) { bestErr = err; bestPitch = p; }
      }
      if (bestErr > m.fval("pearl-follow-max-error")) { stage_ = 0; return; }
      if (!swap_.swapTo(g, s.self, "pearl") && !holdingLike(s.self, "pearl")) { stage_ = 0; return; }
      rot::snap(yaw, bestPitch);
      g.useItem();
      rot::snap(s.self.yaw, s.self.pitch);
      stage_ = 2;
      swapBack_.reset();
    } else if (stage_ == 2) {
      if (!swapBack_.elapsed(rangeMs(m, "pearl-follow-swap-back-delay"))) return;
      swap_.back(g, s.self);
      stage_ = 3;
    } else if (stage_ == 3) {
      // re-arm only once the chased pearl is gone, so one pearl = one chase
      bool flying = false;
      for (auto& e : s.entities)
        if (e.handle == pearlHandle_ && !e.dead) { flying = true; break; }
      if (!flying) {
        stage_ = 0;
        pearlHandle_ = 0;
      }
    }
  }
};
REGISTER_BEHAVIOR(PearlFollowB, "pearl-follow");
} // namespace

// ============================================================ Pearl Trajectory
namespace {
struct PearlTrajectoryB : Behavior {
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled.load() || !s.inGame) return;
    if (!holdingLike(s.self, "pearl")) return; // path of the pearl we would throw
    Vec3 v0 = mcLookDir(s.self.yaw, s.self.pitch) * 1.5f;
    std::vector<Vec3> path;
    Vec3 landing = simulatePearl(s.self.eye, v0, 150, &path);
    uint32_t col = m.bval("pearl-trajectory-theme-color") ? theme::accent() : m.cval("pearl-trajectory-line-color");
    if (m.bval("pearl-trajectory-render-line")) {
      for (size_t i = 1; i < path.size(); i++) {
        Vec2 a, b;
        if (w2s(s, path[i - 1], a) && w2s(s, path[i], b))
          dl.line(a, b, col, 1.6f);
      }
    }
    if (!m.bval("pearl-trajectory-landing-tag")) return;
    Vec2 lp;
    if (!w2s(s, landing, lp)) return;
    std::string tag = "landing";
    float size = 13.f * m.fval("pearl-trajectory-tag-scale");
    Vec2 ts = dl.textSize(tag, size);
    if (m.bval("pearl-trajectory-tag-background"))
      dl.rectFilled(Vec2(lp.x - ts.x * 0.5f - 6.f, lp.y - ts.y - 6.f),
                    Vec2(lp.x + ts.x * 0.5f + 6.f, lp.y + 4.f),
                    m.cval("pearl-trajectory-tag-bg-color"), 5.f);
    dl.text(Vec2(lp.x - ts.x * 0.5f, lp.y - ts.y - 4.f), tag, col, size);
  }
};
REGISTER_BEHAVIOR(PearlTrajectoryB, "pearl-trajectory");
} // namespace

} // namespace grinch::bh::pfx
