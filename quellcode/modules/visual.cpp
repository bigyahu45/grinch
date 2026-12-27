// GRINCH visual behaviors (15 modules): hud, name-tags, outlines, trajectories, block-esp,
// radar, freelook, target-indicator, chat, player-esp, chams, fireballs, item-esp,
// bed-plates, tracers.
#include "modules/helpers.h"
#include "modules/managers.h"
#include "core/branding.h"
#include <cmath>
#include <algorithm>
#include <cctype>
#include <queue>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace grinch::bh {
using namespace grinch;

#define REGISTER_BEHAVIOR(cls, id) \
  static const bool s_reg_##cls = \
    grinch::Behavior::registerBehavior(id, [] { return std::unique_ptr<grinch::Behavior>(new cls()); })

static const char* kClientVer = GRINCH_VERSION; // set by CMake

// Players visible to visual modules: not dead, not bot-filtered, invisible honored.
static bool entityShown(const GameSnapshot& s, const EntityInfo& e, bool invisiblesOk) {
  (void)s;
  if (e.dead || e.kind != EntKind::Player) return false;
  if (e.invisible && !invisiblesOk) return false;
  Module* ab = client().mm().byId("anti-bot");
  if (ab && ab->enabled.load() && ab->bval("anti-bot-ignore-for-visuals") && isBotMarked(e.handle)) return false;
  return true;
}
static float chunkRange(float chunks) { return chunks <= 0.f ? 100000.f : chunks * 16.f; }

// Color lerp in 0xAARRGGBB.
static uint32_t lerpColor(uint32_t a, uint32_t b, float t) {
  return theme::mix(a, b, std::max(0.f, std::min(1.f, t)));
}
static uint32_t withAlpha(uint32_t c, uint32_t alpha) { return (c & 0x00FFFFFFu) | (alpha << 24); }

// What the ESP boxes have in common: these entities, nearest first, at most `limit` of them.
template <class Want>
static std::vector<const EntityInfo*> nearest(const GameSnapshot& s, float maxDist, int limit, Want want) {
  std::vector<const EntityInfo*> out;
  for (auto& e : s.entities)
    if (want(e) && s.self.pos.distTo(effPos(s, e)) <= maxDist) out.push_back(&e);
  std::sort(out.begin(), out.end(), [&](const EntityInfo* a, const EntityInfo* b) { return s.self.pos.distToSqr(a->pos) < s.self.pos.distToSqr(b->pos); });
  if ((int)out.size() > limit) out.resize((size_t)std::max(0, limit));
  return out;
}
// "minecraft:diamond_sword" -> "Diamond Sword"
static std::string itemText(const std::string& id) {
  const size_t c = id.find(':');
  std::string out = c == std::string::npos ? id : id.substr(c + 1);
  bool start = true;
  for (char& ch : out) {
    if (ch == '_') ch = ' ';
    if (start) ch = (char)std::toupper((unsigned char)ch);
    start = ch == ' ';
  }
  return out == "Air" ? "" : out;
}
static std::string level(const char* name, int n) { return n > 0 ? std::string(" ") + name + " " + std::to_string(n) : ""; }
static std::string weaponEnchants(const GearInfo& g) {
  return level("Sharp", g.sharpness) + level("Power", g.power) + level("Density", g.density) + level("Breach", g.breach);
}
static std::string armorEnchants(const GearInfo& g) { // levels of all pieces together
  return level("Prot", g.protection) + level("Blast", g.blastProt) + level("Fire", g.fireProt) + level("Proj", g.projProt);
}
static std::string handsText(const EntityInfo& e, bool enchants) {
  std::string t = itemText(e.mainHand);
  if (enchants && !t.empty()) t += weaponEnchants(e.gear);
  const std::string off = itemText(e.offHand);
  if (!off.empty()) t += (t.empty() ? "" : " + ") + off;
  return t;
}
static void drawHeart(DrawList& dl, Vec2 at, float s, uint32_t c) { // the font has no heart
  dl.circleFilled(at + Vec2(s * 0.27f, s * 0.36f), s * 0.25f, c, 0, 12);
  dl.circleFilled(at + Vec2(s * 0.73f, s * 0.36f), s * 0.25f, c, 0, 12);
  dl.triangleFilled(at + Vec2(s * 0.05f, s * 0.48f), at + Vec2(s * 0.95f, s * 0.48f), at + Vec2(s * 0.5f, s * 0.95f), c);
}

// The faces of a box that point at the camera.
static void fillBox(const GameSnapshot& snap, const Box3& box, DrawList& dl, uint32_t color) {
  Vec2 projected[8];
  bool visible[8];
  auto camera = snap.camera();
  for (int i = 0; i < 8; ++i) {
    Vec3 p(i & 1 ? box.mx.x : box.mn.x, i & 2 ? box.mx.y : box.mn.y, i & 4 ? box.mx.z : box.mn.z);
    visible[i] = camera.worldToScreen(p, projected[i]) && std::abs(projected[i].x) < 100000 && std::abs(projected[i].y) < 100000;
  }
  auto face = [&](int a, int b, int c, int d) {
    if (!visible[a] || !visible[b] || !visible[c] || !visible[d]) return;
    dl.triangleFilled(projected[a], projected[b], projected[c], color);
    dl.triangleFilled(projected[a], projected[c], projected[d], color);
  };
  if (camera.eye.x < box.mn.x) face(0, 2, 6, 4);
  if (camera.eye.x > box.mx.x) face(1, 5, 7, 3);
  if (camera.eye.y < box.mn.y) face(0, 4, 5, 1);
  if (camera.eye.y > box.mx.y) face(2, 3, 7, 6);
  if (camera.eye.z < box.mn.z) face(0, 1, 3, 2);
  if (camera.eye.z > box.mx.z) face(4, 6, 7, 5);
}

// ================================================================ HUD
namespace {
struct HudB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load() || !hudbox::shown(m)) return;
    float scale = m.fval("hud-scale") * m.fval("hud-hud-scale") / 115.f;
    float base = 16.f * scale;
    bool lowercase = m.bval("hud-lower-case"); // not `lower`: that's the string helper
    bool bg = m.bval("hud-background");
    float hue = guiHue();
    struct Row { std::string text; uint32_t color; float w; };
    std::vector<Row> rows;

    // ---- module list (sorted by width like the GRINCH pages)
    if (client().worldModulesAvailable() && m.bval("hud-module-list")) {
      bool hideC = m.bval("hud-hide-combat"), hideV = m.bval("hud-hide-visuals");
      bool hideM = m.bval("hud-hide-movement"), hideU = m.bval("hud-hide-utility");
      client().mm().forEach([&](Module* mod) {
        if (!mod->enabled.load()) return;
        if (mod->id == "hud") return;
        if (mod->category == Category::Combat && hideC) return;
        if (mod->category == Category::Visual && hideV) return;
        if (mod->category == Category::Movement && hideM) return;
        if (mod->category == Category::Utility && hideU) return;
        std::string label = mod->name;
        if (m.bval("hud-show-module-details")) {
          int shown = 0;
          for (auto& st : mod->settings) {
            if (shown >= 2) break;
            if (st.type == SettingType::Float) {
              char buf[32]; snprintf(buf, sizeof(buf), " %.2f", st.f); label += buf; shown++;
            } else if (st.type == SettingType::Enum) {
              label += " " + (st.i >= 0 && st.i < (int)st.options.size() ? st.options[st.i] : ""); shown++;
            }
          }
        }
        if (m.bval("hud-show-binds")) {
          for (auto& st : mod->settings)
            if (st.type == SettingType::Key && st.key) { label += " [" + keys::name(st.key) + "]"; break; }
        }
        if (lowercase) label = lower(label);
        rows.push_back({label, 0, 0.f});
      });
    }
    float size = 15.f * m.fval("hud-module-scale") * scale;
    for (auto& r : rows) r.w = dl.textSize(r.text, size).x;
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.w > b.w; });

    // More rows than fit on the screen: the last one says how many are missing.
    bool showLogo = m.bval("hud-logo"), showWm = m.bval("hud-watermark");
    const float headH = (showLogo ? base * 1.4f + 4.f : 0.f) + (showWm ? base * 0.8f + 6.f : 0.f);
    const float roomH = (float)snap.windowH - 20.f - headH;
    const size_t fit = (size_t)std::max(1.f, roomH / (size + 4.f));
    if (snap.windowH > 0 && rows.size() > fit) {
      const size_t hidden = rows.size() - (fit - 1);
      rows.resize(fit - 1);
      std::string more = "+" + std::to_string(hidden) + " more";
      rows.push_back({more, 0, dl.textSize(more, size).x});
    }

    // ---- one block: logo, watermark, list. On the right half of the screen it lines up on the right.
    std::string logo = lowercase ? lower(branding::name) : branding::name;
    std::string wm = logo;
    if (m.bval("hud-show-version")) wm += std::string(" ") + kClientVer;
    if (m.bval("hud-fps-counter")) wm += " | " + std::to_string(client().fps) + " fps";
    float logoW = showLogo ? dl.textSize(logo, base * 1.4f).x : 0.f;
    float wmW = showWm ? dl.textSize(wm, base * 0.8f).x : 0.f;
    float blockW = std::max({ logoW, wmW, rows.empty() ? 0.f : std::max(rows.front().w, rows.back().w), 60.f }) + 8.f;
    float blockH = headH + rows.size() * (size + 4.f);
    Vec2 tl = hudbox::place(m, snap, blockW, std::max(blockH, 20.f), (float)snap.windowW - blockW - 8.f, 10.f);
    bool right = tl.x + blockW * 0.5f > snap.windowW * 0.5f;
    auto lineX = [&](float w) { return right ? tl.x + blockW - w - 4.f : tl.x + 4.f; };
    float y = tl.y;
    bool shadow = m.bval("hud-drop-shadow");

    if (showLogo) {
      float lx = lineX(logoW);
      for (size_t i = 0; i < logo.size(); i++) {
        uint32_t c = theme::hueColor(hue, 0.8f + 0.2f * (float)i / std::max(1, (int)logo.size() - 1));
        if (shadow) dl.text(Vec2(lx + 1.f, y + 1.f), std::string(1, logo[i]), 0x99000000u, base * 1.4f);
        dl.text(Vec2(lx, y), std::string(1, logo[i]), c, base * 1.4f);
        lx += dl.textSize(std::string(1, logo[i]), base * 1.4f).x;
      }
      y += base * 1.4f + 4.f;
    }
    if (showWm) {
      float wx = lineX(wmW);
      if (bg) dl.rectFilled(Vec2(wx - 3.f, y - 3.f), Vec2(wx + wmW + 3.f, y + base * 0.8f + 3.f), 0xD0111111u, 0.f);
      if (shadow) dl.text(Vec2(wx, y + 1.f), wm, 0x99000000u, base * 0.8f);
      dl.text(Vec2(wx, y), wm, theme::TEXT, base * 0.8f);
      y += base * 0.8f + 6.f;
    }
    for (size_t i = 0; i < rows.size(); i++) {
      uint32_t col = theme::hueColor(hue, 1.f - 0.15f * (rows.size() > 1 ? (float)i / (float)(rows.size() - 1) : 0.f));
      float rx = lineX(rows[i].w);
      if (bg) dl.rectFilled(Vec2(rx - 4.f, y - 2.f), Vec2(rx + rows[i].w + 4.f, y + size + 2.f), 0xD0111111u, 0.f);
      if (shadow) dl.text(Vec2(rx - 1.f, y + 1.f), rows[i].text, 0x99000000u, size);
      dl.text(Vec2(rx, y), rows[i].text, col, size);
      y += size + 4.f;
    }

    // notifications: drawn by the client every frame (drawNotifications below),
    // so bind presses show even with the HUD off; hud-notifications hides them
  }
};
REGISTER_BEHAVIOR(HudB, "hud");
} // namespace

// Toasts (module toggles, bind presses): bottom-right, newest at the bottom,
// stacked upward; each slides in from the right and fades out at the end.
void drawNotifications(const GameSnapshot& snap, DrawList& back, float scale) {
  float ny = (float)snap.windowH - 12.f;
  uint64_t now = nowMs();
  auto& ns = client().notifications;
  for (auto it = ns.rbegin(); it != ns.rend(); ++it) {
    const Notification& n = *it;
    float age = (float)(now - n.born) / 1000.f;
    float remain = n.life - age;
    if (remain < 0) continue;
    float alpha = remain < 0.4f ? remain / 0.4f : 1.f;
    float in = std::min(1.f, age / 0.15f);           // slide-in progress
    float slide = (1.f - in) * (1.f - in) * 40.f;     // ease-out from 40px right
    float size = 14.f * scale;
    // a warning is no use behind the menu
    DrawList& dl = n.color == theme::ORANGE && client().menuOpen.load() && client().front ? *client().front : back;
    Vec2 ts = dl.textSize(n.text, size);
    float w = ts.x + 38.f, h = ts.y + 16.f;
    Vec2 tl((float)snap.windowW - 12.f - w + slide, ny - h);
    dl.rectFilled(tl, Vec2(tl.x + w, tl.y + h), withAlpha(theme::tint(theme::INK), (uint32_t)(0xF2 * alpha * in)), 0.f);
    dl.rectFilled(tl, Vec2(tl.x + 10.f, tl.y + h),
                  withAlpha(n.color, (uint32_t)(0xFF * alpha * in)), 0.f);
    dl.text(Vec2(tl.x + 25.f, tl.y + 8.f), n.text, withAlpha(theme::text(), (uint32_t)(0xFF * alpha * in)), size);
    ny = tl.y - 6.f;
  }
}

// ================================================================ Name Tags
namespace {
struct NameTagsB : Behavior {
  bool hidden_ = false;
  uint64_t rehideAt_ = 0;
  void onDisable(Module&) override {
    if (hidden_)
      if (Game* g = client().game()) g->setNametagsVisible(true);
    hidden_ = false;
    rehideAt_ = 0;
  }
  void frame(Module& m, Game& g, const GameSnapshot& snap) override {
    if (m.enabled.load() && snap.inGame && m.bval("name-tags-remove-default-tags")) {
      // repeated: players join, servers update their teams
      if (nowMs() >= rehideAt_) { g.setNametagsVisible(false); hidden_ = true; rehideAt_ = nowMs() + 1000; }
    } else if (hidden_) {
      g.setNametagsVisible(true);
      hidden_ = false;
      rehideAt_ = 0;
    }
  }

  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    float maxDist = chunkRange(m.fval("name-tags-range"));
    bool invisibles = m.bval("name-tags-invisibles");
    bool vanilla = m.bval("name-tags-vanilla-tags");

    const float fadeAt = m.fval("name-tags-fade-distance"); // the top of its bar: never
    const bool enchants = m.bval("name-tags-enchantments") || m.bval("name-tags-show-enchants");
    const bool hands = m.bval("name-tags-hands") || m.bval("name-tags-show-held-item");
    const bool armor = m.bval("name-tags-armor") || m.bval("name-tags-show-armour");
    const bool heart = m.bval("name-tags-health"), number = heart || m.bval("name-tags-health-number");

    for (const EntityInfo* ep : nearest(snap, maxDist, (int)m.fval("name-tags-limit"), [&](const EntityInfo& e) { return entityShown(snap, e, invisibles); })) {
      const EntityInfo& e = *ep;
      Vec3 p = effPos(snap, e);
      const float d = snap.self.pos.distTo(p);
      const float show = fadeAt >= 200.f ? 1.f : std::max(0.f, std::min(1.f, (fadeAt - d) / 10.f));
      if (show <= 0.f) continue;
      auto fade = [&](uint32_t c) { return withAlpha(c, (uint32_t)((float)(c >> 24) * show)); };
      Vec3 tagPos(p.x, p.y + e.size.y + 0.35f, p.z);
      Vec2 sp;
      if (!w2s(snap, tagPos, sp)) continue;

      std::string label = e.name;
      uint32_t nameColor = entityColor(snap, e, 0);
      bool friendColored = e.friend_ && nameColor == theme::GREEN;
      bool hasTeamColor = e.teamColor != 0xFFFFFFFFu;
      bool teamColored = !friendColored && hasTeamColor && m.bval("name-tags-team-color");
      if (teamColored) nameColor = e.teamColor;
      else if (m.bval("name-tags-override-name-color") || (hasTeamColor && !friendColored)) nameColor = theme::accent();
      if (number) {
        float hp = std::max(0.f, e.health);
        char buf[32]; snprintf(buf, sizeof(buf), " %.1f", hp);
        label += buf;
      }
      if (m.bval("name-tags-distance")) {
        char buf[32]; snprintf(buf, sizeof(buf), " %dm", (int)d);
        label += buf;
      }
      if (m.bval("name-tags-totem-pops") && e.kind == EntKind::Player) {
        int n = pops::count(e.handle);
        if (n > 0) { char buf[24]; snprintf(buf, sizeof(buf), " -%d", n); label += buf; }
      }

      float size = 15.f;
      if (m.bval("name-tags-distance-scaling")) size = std::max(9.f, std::min(18.f, 260.f / std::max(4.f, d)));
      size *= m.fval("name-tags-scale");

      // what they hold and wear, in smaller lines between the name and the head
      std::vector<std::string> lines;
      if (hands) lines.push_back(handsText(e, enchants));
      if (armor && e.armor > 0.f) lines.push_back("Armor " + std::to_string((int)e.armor) + (enchants ? armorEnchants(e.gear) : ""));
      const float small = size * 0.8f;
      float up = 0.f;
      for (auto& l : lines) if (!l.empty()) up += small + 2.f;

      const float heartW = heart ? size + 3.f : 0.f;
      Vec2 ts = dl.textSize(label, size);
      ts.x += heartW;
      Vec2 tl(sp.x - ts.x * 0.5f, sp.y - ts.y - (up > 0.f ? up + 3.f : 0.f));
      const float textH = ts.y;
      for (auto& l : lines) ts.x = std::max(ts.x, l.empty() ? 0.f : dl.textSize(l, small).x);
      const float left = sp.x - ts.x * 0.5f;
      // black, dark blue, dark red and dark purple names need a light tag to be read at all
      const float lum = 0.2126f * ((nameColor >> 16) & 0xFF) + 0.7152f * ((nameColor >> 8) & 0xFF) + 0.0722f * (nameColor & 0xFF);
      const bool pale = !vanilla && teamColored && lum < 50.f;
      if (!vanilla) {
        uint32_t back = pale ? 0xCCD8D8D8u : 0xAA111111u;
        dl.rectFilled(Vec2(left - 5.f, tl.y - 3.f), Vec2(left + ts.x + 5.f, tl.y + textH + 3.f + up), fade(back), 0.f);
        dl.rectFilled(Vec2(left - 5.f, tl.y - 3.f), Vec2(left - 2.f, tl.y + textH + 3.f + up), fade(teamColored ? nameColor : theme::accent()), 0.f);
      } else { // the game's own look: a faint grey plate and white text
        dl.rectFilled(Vec2(left - 2.f, tl.y - 1.f), Vec2(left + ts.x + 2.f, tl.y + textH + 1.f + up), fade(0x60000000u), 0.f);
        if (!teamColored && !friendColored && !m.bval("name-tags-override-name-color")) nameColor = theme::WHITE;
      }
      if (heart) {
        float hr = std::max(0.f, std::min(1.f, e.health / std::max(1.f, e.maxHealth)));
        drawHeart(dl, Vec2(tl.x, tl.y + (textH - size) * 0.5f), size, fade(lerpColor(theme::RED, theme::GREEN, hr)));
      }
      dl.text(Vec2(tl.x + heartW, tl.y), label, fade(nameColor), size);
      float ly = tl.y + textH + 2.f;
      for (auto& l : lines) {
        if (l.empty()) continue;
        dl.text(Vec2(sp.x - dl.textSize(l, small).x * 0.5f, ly), l, fade(pale ? 0xFF303030u : theme::TEXT), small);
        ly += small + 2.f;
      }
      if (e.invisible) dl.text(Vec2(tl.x, tl.y - size - 2.f), "(invisible)", fade(theme::TEXT_DIM), size * 0.8f);
    }
  }
};
REGISTER_BEHAVIOR(NameTagsB, "name-tags");
} // namespace

// ================================================================ Outlines (glow hulls)
namespace {
struct OutlinesB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    float th = m.fval("outlines-thickness");
    float glow = m.fval("outlines-glow");
    int passes = std::max(1, (int)(glow * 0.7f));
    for (auto& e : snap.entities) {
      if (!entityShown(snap, e, true)) continue;
      Box3 b = entBox(e, 0.f);
      Vec2 tl, br;
      if (!projBox(snap, b, tl, br)) continue;
      uint32_t col = entityColor(snap, e, m.bval("outlines-enemy-color") ? theme::accent() : 0);
      for (int i = 0; i < passes; i++) {
        float grow = (float)i * 1.2f;
        uint32_t alpha = (uint32_t)(0xB0 * (1.f - (float)i / passes));
        uint32_t c = withAlpha(col, alpha);
        dl.rectOutline(Vec2(tl.x - grow, tl.y - grow), Vec2(br.x + grow, br.y + grow),
                       c, th, 3.f + grow * 0.8f);
      }
    }
  }
};
REGISTER_BEHAVIOR(OutlinesB, "outlines");
} // namespace

// ================================================================ Trajectories
namespace {
struct TrajectoriesB : Behavior {
  uint64_t pullStartMs_ = 0;
  bool pulling_ = false;

  static Vec3 lobbed(float yaw, float pitch) { // the game tilts only the upward part, then normalizes
    Vec3 d = mcLookDir(yaw, pitch);
    d.y = mcLookDir(yaw, pitch - 20.f).y;
    return d.normalized();
  }

  struct Sim { Vec3 pos, vel; };
  // Step a projectile one tick; returns false when it hit something.
  bool step(const GameSnapshot& snap, Sim& s, float gravity, float drag, bool thrown, Vec3* hitEnt) {
    const Vec3 from = s.pos;
    projectileTick(s.pos, s.vel, gravity, drag, thrown);
    const Vec3 way = s.pos - from;
    Game* g = client().game();
    // an arrow flies 3 blocks a tick: look at the way there too, not only at where it ends
    const int n = std::max(1, std::min(24, (int)std::ceil(way.length() / 0.25f)));
    for (int i = 1; i <= n; i++) {
      const Vec3 at = from + way * ((float)i / (float)n);
      for (auto& e : snap.entities) {
        if (e.kind == EntKind::Player ? !isEnemyOf(snap, e, true) : (e.dead || (e.kind != EntKind::Hostile && e.kind != EntKind::Passive))) continue;
        Box3 b = entBox(e, 0.1f);
        if (at.x >= b.mn.x && at.x <= b.mx.x && at.y >= b.mn.y && at.y <= b.mx.y && at.z >= b.mn.z && at.z <= b.mx.z) {
          if (hitEnt) *hitEnt = at;
          s.pos = at;
          return false;
        }
      }
      if (g && g->blockAt(at)) { s.pos = at; return false; }
    }
    return true;
  }

  void drawArc(Module& m, const GameSnapshot& snap, DrawList& dl, const Sim& start,
               float gravity, float drag, bool thrown, bool isBow) {
    Sim s = start;
    std::vector<Vec2> pts;
    Vec2 hitEntScr; bool hitEnt = false;
    Vec2 hitBlockScr; bool hitBlock = false;
    int maxTicks = 120;
    for (int t = 0; t < maxTicks && (int)pts.size() < 200; t++) {
      Vec3 entHit;
      bool live = step(snap, s, gravity, drag, thrown, &entHit);
      Vec2 sp;
      if (w2s(snap, s.pos, sp)) pts.push_back(sp);
      if (!live) {
        if (entHit.x != 0.f || entHit.y != 0.f || entHit.z != 0.f) {
          hitEnt = w2s(snap, entHit, hitEntScr) ? true : hitEnt;
        } else {
          hitBlock = w2s(snap, s.pos, hitBlockScr) ? true : hitBlock;
        }
        break;
      }
    }
    uint32_t c0 = m.cval("trajectories-close-color");
    uint32_t c1 = m.cval("trajectories-far-color");
    if (isBow) c0 = m.cval("trajectories-bow-color");
    for (size_t i = 1; i < pts.size(); i++) {
      uint32_t c = lerpColor(c0, c1, (float)i / (float)std::max(1, (int)pts.size()));
      dl.line(pts[i - 1], pts[i], c, 1.6f);
    }
    // hit markers
    if (hitEnt && m.bval("trajectories-show-entity-hit"))
      dl.circleFilled(hitEntScr, 6.f, withAlpha(theme::RED, 0x60), theme::RED, 16);
    if (hitBlock && m.bval("trajectories-show-block-hit")) {
      const uint32_t mark = m.cval("trajectories-color");
      if (m.enumVal("trajectories-indicator-type") == "Circle")
        dl.circleFilled(hitBlockScr, 5.f, withAlpha(mark, 0x60), mark, 16);
      else {
        dl.rectOutline(Vec2(hitBlockScr.x - 5.f, hitBlockScr.y - 5.f),
                      Vec2(hitBlockScr.x + 5.f, hitBlockScr.y + 5.f), mark, 1.5f, 2.f);
      }
    }
  }

  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    Vec3 look = mcLookDir(snap.self.yaw, snap.self.pitch);

    // bow charge tracking
    bool holding = holdingBow(snap);
    bool usingBow = holding && snap.self.usingItem;
    if (usingBow && !pulling_) { pulling_ = true; pullStartMs_ = nowMs(); }
    if (!usingBow) pulling_ = false;

    const std::string& held = snap.self.heldName;
    const bool crossbow = contains(held, "crossbow");
    // Render: which of the held items get a path
    const std::string only = m.enumVal("trajectories-render");
    const bool bowsOk = only == "All" || only == "Bows" || only == (crossbow ? "Crossbow" : "Bow");
    const bool pearlOk = only == "All" || only == "Pearl", restOk = only == "All";
    const Vec3 from = snap.self.eye - Vec3(0, 0.1f, 0); // where the game lets go of it

    if (holding) {
      if (bowsOk && (usingBow || m.bval("trajectories-always-show-bow"))) {
        float power = usingBow && !crossbow ? bowPower((nowMs() - pullStartMs_) / 50.f) : 1.f;
        if (power >= 0.1f) // less and the bow does not shoot
          drawArc(m, snap, dl, Sim{from, look * ((crossbow ? 3.15f : 3.f) * power)}, 0.05f, 0.99f, false, true);
      }
    } else if (contains(held, "ender_pearl")) {
      if (pearlOk) drawArc(m, snap, dl, Sim{from, look * 1.5f}, 0.03f, 0.99f, true, false);
    } else if (!restOk) {
    } else if (contains(held, "snowball") || (contains(held, "egg") && !contains(held, "spawn_egg"))) {
      drawArc(m, snap, dl, Sim{from, look * 1.5f}, 0.03f, 0.99f, true, false);
    } else if (contains(held, "splash_potion") || contains(held, "lingering_potion")) { // thrown 20 degrees above the crosshair
      Vec3 up = lobbed(snap.self.yaw, snap.self.pitch);
      drawArc(m, snap, dl, Sim{from, up * 0.5f}, 0.05f, 0.99f, true, false);
    } else if (contains(held, "experience_bottle")) {
      drawArc(m, snap, dl, Sim{from, lobbed(snap.self.yaw, snap.self.pitch) * 0.7f}, 0.07f, 0.99f, true, false);
    } else if (contains(held, "trident")) {
      if (snap.self.usingItem) drawArc(m, snap, dl, Sim{from, look * 2.5f}, 0.05f, 0.99f, false, false);
    } else if (contains(held, "fire_charge")) {
      drawArc(m, snap, dl, Sim{from, look * 1.1f}, 0.f, 1.f, false, false);
    }

    // in-flight projectiles
    for (auto& e : snap.entities) {
      if (e.dead) continue;
      bool arrow = e.kind == EntKind::Projectile && contains(e.typeName, "arrow");
      bool fireball = e.kind == EntKind::Fireball;
      if (arrow && !m.bval("trajectories-show-arrows")) continue;
      if (fireball && !m.bval("trajectories-show-fireballs")) continue;
      if (!arrow && !fireball) continue;
      Vec3 vel = e.pos - e.prevPos;
      if (vel.length() < 0.01f) continue;
      // that was the last tick's way: slow it down once and go on from here
      if (arrow) { vel = vel * 0.99f; vel.y -= 0.05f; }
      drawArc(m, snap, dl, Sim{e.pos, vel}, arrow ? 0.05f : 0.f, arrow ? 0.99f : 1.f, false, false);
    }
  }
};
REGISTER_BEHAVIOR(TrajectoriesB, "trajectories");
} // namespace

// ================================================================ Block ESP
namespace {
struct BlockEspB : Behavior {
  struct Entry { Box3 box; uint32_t color; };
  struct Section { BlockScanSection location; float distance; };
  struct Candidate {
    Vec3 cell;
    float distance;
    bool operator<(const Candidate& other) const { return distance < other.distance; }
  };
  static constexpr size_t maxResults = 400;
  static constexpr int sectionsPerTick = 8;
  std::vector<Entry> found_;
  std::vector<Section> sections_;
  std::vector<Vec3> cells_;
  std::priority_queue<Candidate> nearest_;
  BlockScanTargets targets_;
  Vec3 center_;
  uint64_t world_ = 0, nextScan_ = 0;
  size_t section_ = 0, cell_ = 0;
  int radius_ = 0, top_ = 0;
  bool requireAir_ = false;

  static BlockScanTargets targets(const Module& m) {
    BlockScanTargets out;
    auto add = [&](const char* key, uint32_t color, std::initializer_list<const char*> blocks) {
      if (m.bval(key)) for (auto name : blocks) out.emplace(name, color);
    };
    auto ore = [&](const char* key, uint32_t color, std::string name) {
      if (m.bval(key)) {
        out.emplace(name, color);
        out.emplace("deepslate_" + name, color);
      }
    };
    ore("block-esp-diamond", 0xFF55E0FFu, "diamond_ore");
    ore("block-esp-emerald", 0xFF55E07Fu, "emerald_ore");
    ore("block-esp-coal", 0xFF737373u, "coal_ore");
    ore("block-esp-iron", 0xFFE8E6E3u, "iron_ore");
    ore("block-esp-copper", 0xFFCF9065u, "copper_ore");
    ore("block-esp-gold", 0xFFFFE066u, "gold_ore");
    ore("block-esp-redstone", 0xFFFF5C5Cu, "redstone_ore");
    ore("block-esp-lapis", 0xFF5588FFu, "lapis_ore");
    add("block-esp-ancient-debris", 0xFFB87133u, {"ancient_debris", "netherite_block"});
    add("block-esp-obsidian", 0xFF9510ACu, {"obsidian"});
    add("block-esp-quartz", 0xFFE8E6E3u, {"nether_quartz_ore"});
    add("block-esp-nether-gold", 0xFFFFE066u, {"nether_gold_ore"});
    add("block-esp-gilded", 0xFFD6A937u, {"gilded_blackstone"});
    add("block-esp-raw-blocks", 0xFFD4A1B1u, {"raw_iron_block", "raw_copper_block", "raw_gold_block"});
    add("block-esp-spawners", 0xFF9A96A0u, {"spawner"});
    add("block-esp-tnt", 0xFFFF7251u, {"tnt"});
    add("block-esp-anchor", 0xFFE87CC9u, {"respawn_anchor"});
    add("block-esp-portal", 0xFFC083FCu, {"nether_portal"});
    add("block-esp-portal", 0xFF6386F1u, {"end_portal", "end_portal_frame"});
    if (m.bval("block-esp-beds"))
      for (const auto& bed : kBedBlocks) out.emplace(bed, 0xFFFF5C5Cu);
    if (m.bval("block-esp-chests")) {
      add("block-esp-targets-chests", m.cval("block-esp-chests-color"), {"chest"});
      add("block-esp-targets-trapped-chests", m.cval("block-esp-trapped-chests-color"), {"trapped_chest"});
      add("block-esp-targets-ender-chests", m.cval("block-esp-ender-chests-color"), {"ender_chest"});
    }
    add("block-esp-targets-shulker-boxes", m.cval("block-esp-shulkers-color"), {"shulker_box"});
    if (m.bval("block-esp-targets-shulker-boxes"))
      for (const auto& bed : kBedBlocks) out.emplace(bed.substr(0, bed.size() - 4) + "_shulker_box", m.cval("block-esp-shulkers-color"));
    add("block-esp-targets-barrels", m.cval("block-esp-barrels-color"), {"barrel"});
    add("block-esp-targets-hoppers", m.cval("block-esp-hoppers-color"), {"hopper"});
    add("block-esp-targets-dispensers", m.cval("block-esp-dispensers-color"), {"dispenser"});
    add("block-esp-targets-droppers", m.cval("block-esp-droppers-color"), {"dropper"});
    add("block-esp-targets-furnaces", m.cval("block-esp-furnaces-color"), {"furnace", "blast_furnace", "smoker"});
    add("block-esp-targets-brewing-stands", m.cval("block-esp-brewing-stands-color"), {"brewing_stand"});
    std::istringstream custom(m.sval("block-esp-custom"));
    for (std::string name; std::getline(custom, name, ',');) {
      auto start = name.find_first_not_of(" \t\r\n");
      if (start == std::string::npos) continue;
      name = name.substr(start, name.find_last_not_of(" \t\r\n") - start + 1);
      for (auto& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
      if (name.compare(0, 10, "minecraft:") == 0) name.erase(0, 10);
      if (!name.empty()) out.emplace(std::move(name), 0xFFE2E8B0u);
    }
    bool customColor = m.bval("block-esp-custom-color");
    for (auto& target : out)
      target.second = (customColor ? m.cval("block-esp-color") : target.second) | 0xFF000000u;
    return out;
  }

  void clear() {
    found_.clear();
    sections_.clear();
    cells_.clear();
    nearest_ = {};
    section_ = cell_ = 0;
    nextScan_ = 0;
  }

  void onDisable(Module&) override { clear(); }

  void frame(Module& m, Game& game, const GameSnapshot& snap) override {
    if (!m.enabled.load()) return;
    uint64_t world = snap.inGame ? game.activityWorld() : 0;
    if (!snap.inGame || world != world_) {
      clear();
      world_ = world;
    }
  }

  void publish(Game& game, std::priority_queue<Candidate> candidates) {
    found_.clear();
    while (!candidates.empty()) {
      Entry entry{};
      if (game.blockScanBox(candidates.top().cell, targets_, entry.box, entry.color)) found_.push_back(entry);
      candidates.pop();
    }
  }

  void tick(Module& m, Game& game, const GameSnapshot& snap) override {
    if (!snap.inGame) return;
    int radius = int(std::clamp(m.fval("block-esp-range"), 1.f, 128.f));
    int top = int(std::clamp(m.fval("block-esp-max-y"), -64.f, 320.f));
    if (top == 320) top = 2048;
    auto nextTargets = targets(m);
    bool requireAir = m.bval("block-esp-require-air");
    if (radius != radius_ || top != top_ || requireAir != requireAir_ || nextTargets != targets_) {
      clear();
      radius_ = radius;
      top_ = top;
      requireAir_ = requireAir;
      targets_ = std::move(nextTargets);
    }
    if (targets_.empty()) return;
    if (center_.distToSqr(snap.self.pos) > 16.f * 16.f) clear();
    const uint64_t now = snap.time;
    const float radiusSq = float(radius_ * radius_);
    if (sections_.empty()) {
      if (now < nextScan_) return;
      center_ = snap.self.pos;
      std::vector<BlockScanSection> nearby;
      game.blockScanSections(center_, radius_, nearby);
      for (auto section : nearby) {
        Vec3 min(float(section.chunk.x * 16), float(section.y * 16), float(section.chunk.z * 16));
        if (min.y > top_) continue;
        Vec3 closest(std::clamp(center_.x, min.x, min.x + 16), std::clamp(center_.y, min.y, min.y + 16),
                     std::clamp(center_.z, min.z, min.z + 16));
        float distance = center_.distToSqr(closest);
        if (distance <= radiusSq) sections_.push_back({section, distance});
      }
      std::sort(sections_.begin(), sections_.end(), [](const Section& a, const Section& b) { return a.distance < b.distance; });
    }

    int sectionsLeft = sectionsPerTick, exposureChecksLeft = 128;
    for (;;) {
      if (cell_ == cells_.size()) {
        if (section_ == sections_.size() || sectionsLeft == 0) break;
        const Section& section = sections_[section_++];
        if (nearest_.size() == maxResults && section.distance > nearest_.top().distance) {
          section_ = sections_.size();
          break;
        }
        --sectionsLeft;
        game.scanBlockSection(section.location, targets_, cells_);
        cell_ = 0;
        continue;
      }
      const Vec3 cell = cells_[cell_];
      float distance = center_.distToSqr(cell + Vec3(0.5f, 0.5f, 0.5f));
      if (cell.y > top_ || distance > radiusSq || (nearest_.size() == maxResults && distance >= nearest_.top().distance)) {
        ++cell_;
        continue;
      }
      if (requireAir_ && exposureChecksLeft == 0) break;
      ++cell_;
      if (requireAir_) {
        --exposureChecksLeft;
        static const Vec3 neighbors[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        if (std::all_of(std::begin(neighbors), std::end(neighbors), [&](Vec3 offset) { return game.blockAt(cell + offset); }))
          continue;
      }
      if (nearest_.size() == maxResults) nearest_.pop();
      nearest_.push({cell, distance});
    }
    if (section_ != sections_.size() || cell_ != cells_.size()) {
      if (found_.empty() && !nearest_.empty()) publish(game, nearest_);
      return;
    }
    publish(game, std::move(nearest_));
    nearest_ = {};
    section_ = cell_ = 0;
    sections_.clear();
    cells_.clear();
    nextScan_ = now + 700;
  }

  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load() || !snap.inGame || found_.empty()) return;
    int style = m.ival("block-esp-style");
    float width = m.fval("block-esp-thickness");
    auto alpha = uint8_t(std::clamp(m.fval("block-esp-fill-opacity"), 0.05f, 0.6f) * 255);
    bool tracers = m.bval("block-esp-tracers");
    auto camera = snap.camera();
    Vec2 crosshair(camera.screenW * .5f, camera.screenH * .5f);
    for (const auto& entry : found_) {
      if (style != 1 && dl.triangleFilled) fillBox(snap, entry.box, dl, withAlpha(entry.color, alpha));
      if (style != 0) drawBox3D(dl, snap, entry.box, entry.color, width);
      Vec2 at;
      if (tracers && camera.worldToScreen((entry.box.mn + entry.box.mx) * 0.5f, at) &&
          std::abs(at.x) < 100000 && std::abs(at.y) < 100000)
        dl.line(crosshair, at, entry.color, width);
    }
  }
};
REGISTER_BEHAVIOR(BlockEspB, "block-esp");
} // namespace

// ================================================================ Radar
namespace {
struct RadarB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load() || !hudbox::shown(m)) return;
    if (!snap.inGame) return;
    float scale = m.fval("radar-scale");
    float radius = 80.f * scale;
    Vec2 corner = hudbox::place(m, snap, radius * 2.f, radius * 2.f, 24.f, (float)snap.windowH - 24.f - radius * 2.f);
    Vec2 center(corner.x + radius, corner.y + radius);

    float dist = std::max(1.f, m.fval("radar-distance"));
    std::string type = m.enumVal("radar-target-type");

    dl.circleFilled(center, radius, 0x55111111u, 0xCC232323u, 40);
    dl.line(Vec2(center.x - radius, center.y), Vec2(center.x + radius, center.y), 0x33E8E6E3u, 1.f);
    dl.line(Vec2(center.x, center.y - radius), Vec2(center.x, center.y + radius), 0x33E8E6E3u, 1.f);

    for (auto& e : snap.entities) {
      if (e.dead) continue;
      bool isFireball = e.kind == EntKind::Fireball;
      if (isFireball && !m.bval("radar-fireballs")) continue;
      if (!isFireball && !targetMatch(e, type)) continue;
      if (e.kind == EntKind::Player && !entityShown(snap, e, true)) continue;

      Vec3 rel = e.pos - snap.self.pos;
      float d = std::sqrt(rel.x * rel.x + rel.z * rel.z);
      if (d > dist) continue;
      Vec2 p = center + mapOffset(rel, snap.cameraYaw) * (radius / dist); // turns with the view
      if ((p - center).length() > radius - 3.f) {
        Vec2 dir = (p - center).normalized();
        p = center + dir * (radius - 4.f);
      }
      uint32_t col = isFireball ? theme::RED : entityColor(snap, e, m.bval("radar-enemy-color") ? theme::accent() : 0);
      dl.circleFilled(p, isFireball ? 3.f : (e.kind == EntKind::Player ? 4.f : 3.f), col, col, 10);
    }
    // self marker (triangle pointing up)
    dl.circleFilled(center, 3.5f, theme::accent(), theme::accent(), 8);
  }
};
REGISTER_BEHAVIOR(RadarB, "radar");
} // namespace

// ================================================================ Freelook
namespace {
struct FreelookB : Behavior {
  KeyEdge key_;
  bool active_ = false, detached_ = false;
  float baseYaw_ = 0, basePitch_ = 0;
  void onEnable(Module&) override {
    client().setModuleEnabled(client().mm().byId("freecam"), false);
  }
  void frame(Module& m, Game& game, const GameSnapshot& snap) override {
    if (!m.enabled.load()) { end(game); return; }
    if (!snap.inGame || snap.onScreen || client().gameplayPaused()) { end(game); return; }
    int k = m.kval("freelook-key");
    bool held = k != 0 && key_.held(k);
    if (!held) { end(game); return; }

    if (game.setFreelook(true, m.fval("freelook-distance"), m.bval("freelook-view-clip"), m.bval("freelook-third-person"), m.bval("freelook-restrict-pitch"))) {
      detached_ = true; // the camera turns on its own, the body needs no help
      return;
    }
    if (!active_) {
      active_ = true;
      baseYaw_ = snap.self.yaw;      // remember where we were walking
      basePitch_ = snap.self.pitch;
    }
    // keep the body walking the pre-freelook direction while the eyes wander
    bool anyWasd = client().keyDown(keys::K_W) || client().keyDown(keys::K_A) ||
                   client().keyDown(keys::K_S) || client().keyDown(keys::K_D);
    if (anyWasd) driveKeys(game, snap, baseYaw_);
    if (m.bval("freelook-restrict-pitch")) {
      float p = snap.self.pitch;
      if (p > 89.f || p < -89.f) rot::write(snap.self.yaw, std::max(-89.f, std::min(89.f, p)), rot::Prio::Camera);
    }
    // view-clip / distance are camera-side flourishes; the view follows the player here.
  }
  void end(Game& game) {
    if (detached_) { game.setFreelook(false); detached_ = false; }
    if (!active_) return;
    active_ = false;
    releaseDriveKeys(game);
    rot::snap(baseYaw_, basePitch_); // snap back like classic freelook (one-shot, beats any aim)
  }
  void onDisable(Module&) override { if (Game* g = client().game()) end(*g); }
};
REGISTER_BEHAVIOR(FreelookB, "freelook");
} // namespace

// ================================================================ Target Indicator
namespace {
struct TargetIndicatorB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!m.bval("target-indicator-show-indicator")) return;
    if (!snap.inGame) return;
    // the shared combat target (what aim/aura/strafe agree on), then whoever just
    // hit us, else the best target under the crosshair
    const EntityInfo* t = tgt::primary(snap);
    if (!t) t = tgt::attacker(snap);
    if (!t)
      t = bestTarget(snap, "Players", reachLimit() + 1.f, 60.f, true);
    if (!t) return;

    Vec3 p = aimPoint(snap, *t, true);
    Vec2 sp;
    if (!w2s(snap, p, sp)) return;
    float pulse = std::sin((float)(nowMs() % 600) / 600.f * 6.2831853f) * 3.f;
    uint32_t col = m.bval("target-indicator-override-visual-colors") ? theme::accent() : theme::RED;
    if (m.enumVal("target-indicator-mode") == "Square") {
      const float r = 16.f + pulse;
      if (m.enumVal("target-indicator-type") == "Circle") dl.rectFilled(sp - Vec2(r, r), sp + Vec2(r, r), withAlpha(col, 0x40), 0.f);
      dl.rectOutline(sp - Vec2(r, r), sp + Vec2(r, r), col, 1.6f, 0.f);
    } else if (m.enumVal("target-indicator-type") == "Ring") {
      dl.circle(sp, 18.f + pulse, col, 28, 1.6f);
      dl.circle(sp, 13.f - pulse * 0.5f, withAlpha(col, 0x80), 24, 1.f);
    } else {
      dl.circleFilled(sp, 10.f, withAlpha(col, 0x40), col, 24);
    }
  }
};
REGISTER_BEHAVIOR(TargetIndicatorB, "target-indicator");
} // namespace

// ================================================================ Chat
namespace {
struct ChatB : Behavior {
  static std::string shorten(const std::string& t, size_t n) {
    if (t.size() <= n) return t;
    while (n > 0 && (t[n] & 0xC0) == 0x80) n--; // never half a character
    return t.substr(0, n) + "...";
  }
  uint64_t keySeq_ = 0;
  uint64_t seen_ = 0; // stamp of the newest line already announced
  bool primed_ = false;
  // Words onto the next line when one is wider than `room`.
  static std::vector<std::string> wrap(DrawList& dl, const std::string& text, float size, float room) {
    std::vector<std::string> out(1);
    auto fits = [&](const std::string& t) { return dl.textSize(t, size).x <= room; };
    for (auto& word : split(text, ' ')) {
      const std::string longer = out.back().empty() ? word : out.back() + " " + word;
      if (fits(longer)) { out.back() = longer; continue; }
      if (!out.back().empty()) out.emplace_back();
      for (size_t i = 0; i < word.size();) { // a word that is too long by itself: cut between characters
        size_t n = 1;
        while (i + n < word.size() && ((word[i + n] & 0xC0) == 0x80)) n++;
        if (!out.back().empty() && !fits(out.back() + word.substr(i, n))) out.emplace_back();
        out.back() += word.substr(i, n);
        i += n;
      }
    }
    return out;
  }
  // The game's own closed chat is skipped while drawing (GrinchChatHook). Its "Chat: Hidden" option
  // is no replacement: with it Minecraft refuses to open the chat, and it survives a crash. Older
  // versions set it, so it is put back here.
  void onEnable(Module&) override { if (Game* g = client().game()) g->setChatVisible(true); primed_ = false; }

  void frame(Module& m, Game& game, const GameSnapshot& snap) override {
    if (!m.enabled.load()) return;
    // notify on new lines
    const uint64_t newest = snap.chat.empty() ? seen_ : snap.chat.back().stamp;
    if (primed_ && m.bval("chat-notifications"))
      for (const ChatLine& line : snap.chat)
        if (line.stamp > seen_ && !line.text.empty()) client().notify(shorten(line.text, 60), theme::accent(), 4.f);
    seen_ = newest;

    // an extra key for the chat; the game's own chat key keeps working by itself
    // (counted presses: a short tap can start and end between two frames)
    int k = m.kval("chat-key");
    const uint64_t seq = client().keySeq.load();
    const bool tapped = primed_ && seq != keySeq_ && client().lastKey.load() == k;
    keySeq_ = seq;
    primed_ = true;
    if (k && tapped && !snap.onScreen && !client().menuOpen.load()) game.openChat();
  }

  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    if (nowMs() - client().gameChatMs.load() < 100) return; // the opened chat shows the lines itself
    float scale = m.fval("chat-scale");
    float tsize = 15.f * m.fval("chat-text-size") * scale;
    float lh = tsize + 3.f;
    bool right = m.enumVal("chat-position") == "Right";

    uint64_t now = nowMs();
    int n = std::min((int)snap.chat.size(), 12);
    float y = (float)snap.windowH * 0.8f - lh; // above the hotbar and the hearts, like the game's own
    int rows = 0;
    for (int i = 0; i < n && rows < 12; i++) {
      const ChatLine& line = snap.chat[snap.chat.size() - 1 - i]; // the newest line at the bottom
      float age = now > line.addedTime ? (float)(now - line.addedTime) / 1000.f : 0.f;
      float alpha = age > 8.f ? std::max(0.f, 1.f - (age - 8.f) / 2.f) : 1.f;
      if (alpha <= 0.f) continue;
      auto parts = wrap(dl, line.text, tsize, (float)snap.windowW * 0.4f);
      for (size_t k = parts.size(); k-- > 0; rows++) {
        Vec2 ts = dl.textSize(parts[k], tsize);
        float x = right ? (float)snap.windowW - 16.f - ts.x : 14.f;
        Vec2 tl(x, y);
        dl.rectFilled(Vec2(tl.x - 6.f, tl.y - 2.f), Vec2(tl.x + ts.x + 6.f, tl.y + lh - 2.f), withAlpha(0xAA111111u, (uint32_t)(0xAA * alpha)), 4.f);
        dl.text(tl, parts[k], withAlpha(theme::TEXT, (uint32_t)(0xFF * alpha)), tsize);
        y -= lh;
      }
    }
  }
};
REGISTER_BEHAVIOR(ChatB, "chat");
} // namespace

// ================================================================ Player ESP
namespace {
// top to bottom, in bands that follow the rounded corners
void fillGradient(DrawList& dl, Vec2 tl, Vec2 br, uint32_t top, uint32_t bottom, float r) {
  if (top == bottom) { dl.rectFilled(tl, br, top, r); return; }
  const float h = br.y - tl.y;
  const int n = std::max(2, std::min(24, (int)(h / 4.f)));
  for (int i = 0; i < n; i++) {
    const float y0 = h * (float)i / (float)n, y1 = h * (float)(i + 1) / (float)n;
    const float edge = std::min((y0 + y1) * 0.5f, h - (y0 + y1) * 0.5f);
    const float in = edge < r ? r - std::sqrt(std::max(0.f, r * r - (r - edge) * (r - edge))) : 0.f;
    dl.rectFilled(Vec2(tl.x + in, tl.y + y0), Vec2(br.x - in, tl.y + y1), lerpColor(top, bottom, ((float)i + 0.5f) / (float)n), 0.f);
  }
}
void outlineGradient(DrawList& dl, Vec2 tl, Vec2 br, uint32_t top, uint32_t bottom, float th) {
  dl.line(tl, Vec2(br.x, tl.y), top, th);
  dl.line(Vec2(tl.x, br.y), br, bottom, th);
  const int n = 12;
  for (int i = 0; i < n; i++) {
    const float y0 = tl.y + (br.y - tl.y) * (float)i / (float)n, y1 = tl.y + (br.y - tl.y) * (float)(i + 1) / (float)n;
    const uint32_t c = lerpColor(top, bottom, ((float)i + 0.5f) / (float)n);
    dl.line(Vec2(tl.x, y0), Vec2(tl.x, y1), c, th);
    dl.line(Vec2(br.x, y0), Vec2(br.x, y1), c, th);
  }
}

// "Targets" of Player ESP
bool espWants(const Module& m, const EntityInfo& e) {
  auto on = [&](const char* what) { return m.bval((std::string("player-esp-targets-") + what).c_str()); };
  const size_t c = e.typeName.find(':');
  const std::string n = c == std::string::npos ? e.typeName : e.typeName.substr(c + 1);
  auto is = [&](std::initializer_list<const char*> names) { return std::any_of(names.begin(), names.end(), [&](const char* x) { return n == x; }); };
  switch (e.kind) {
    case EntKind::Player: return on("players");
    case EntKind::Crystal: return on("crystals");
    case EntKind::Item: return on("items");
    case EntKind::Projectile: case EntKind::Fireball: return on("projectiles");
    case EntKind::Hostile: case EntKind::Passive: break;
    default:
      if (contains(n, "boat") || contains(n, "raft") || contains(n, "minecart")) return on("vehicles");
      return on("decorations") && is({"item_frame", "glow_item_frame", "painting", "leash_knot"});
  }
  if (n == "armor_stand") return on("decorations");
  return (e.kind == EntKind::Hostile && on("monsters")) ||
    (on("bosses") && is({"ender_dragon", "wither", "warden", "elder_guardian"})) ||
    (on("nether") && is({"blaze", "ghast", "happy_ghast", "magma_cube", "piglin", "piglin_brute", "zombified_piglin", "hoglin", "zoglin", "strider", "wither_skeleton"})) ||
    (on("end") && is({"enderman", "endermite", "shulker", "ender_dragon"})) ||
    (on("aquatic") && is({"cod", "salmon", "tropical_fish", "pufferfish", "squid", "glow_squid", "dolphin", "turtle", "axolotl", "tadpole", "nautilus", "guardian", "elder_guardian", "drowned"})) ||
    (on("tameable") && is({"wolf", "cat", "parrot", "horse", "donkey", "mule", "llama", "trader_llama", "camel", "nautilus"})) ||
    (on("ambient") && n == "bat") ||
    (on("friendly") && e.kind == EntKind::Passive && n != "bat");
}

struct PlayerEspB : Behavior {
  void healthBar(Module& m, DrawList& dl, const EntityInfo& e, Vec2 tl, Vec2 br) {
    const std::string side = m.enumVal("player-esp-health-position");
    const bool flat = side == "Bottom" || side == "Top";
    const float frac = std::max(0.f, std::min(1.f, e.health / std::max(1.f, e.maxHealth)));
    const uint32_t col = lerpColor(m.cval("player-esp-health-low"), m.cval("player-esp-health-high"), frac);
    const Vec2 a = side == "Right" ? Vec2(br.x + 3.f, tl.y) : side == "Bottom" ? Vec2(tl.x, br.y + 3.f) : side == "Top" ? Vec2(tl.x, tl.y - 7.f) : Vec2(tl.x - 7.f, tl.y);
    const Vec2 b = flat ? Vec2(br.x, a.y + 4.f) : Vec2(a.x + 4.f, br.y);
    dl.rectFilled(a, b, 0x99000000u, 2.f);
    const Vec2 fa = flat ? a : Vec2(a.x, b.y - (b.y - a.y) * frac), fb = flat ? Vec2(a.x + (b.x - a.x) * frac, b.y) : b;
    dl.rectFilled(fa, fb, col, 2.f);
    if (m.bval("player-esp-health-shine") && frac > 0.f) { // a highlight that runs along the bar
      const float t = (float)(nowMs() % 1600) / 1600.f, from = std::max(0.f, t - 0.12f), to = std::min(1.f, t + 0.12f);
      const Vec2 way = fb - fa;
      if (flat) dl.rectFilled(Vec2(fa.x + way.x * from, fa.y), Vec2(fa.x + way.x * to, fb.y), 0x70FFFFFFu, 0.f);
      else dl.rectFilled(Vec2(fa.x, fb.y - way.y * to), Vec2(fb.x, fb.y - way.y * from), 0x70FFFFFFu, 0.f);
    }
    if (m.bval("player-esp-health-text")) {
      const std::string t = std::to_string((int)std::ceil(e.health));
      const Vec2 ts = dl.textSize(t, 11.f);
      const Vec2 at = side == "Right" ? Vec2(b.x + 3.f, fa.y - ts.y * 0.5f) : flat ? Vec2(b.x + 3.f, a.y + 2.f - ts.y * 0.5f) : Vec2(a.x - 3.f - ts.x, fa.y - ts.y * 0.5f);
      dl.text(at + Vec2(1.f, 1.f), t, 0xB0000000u, 11.f);
      dl.text(at, t, theme::TEXT, 11.f);
    }
  }

  // Corners: an L at every corner. Brackets: [ ] at the sides.
  void brackets(DrawList& dl, Vec2 tl, Vec2 br, uint32_t top, uint32_t bottom, float th, bool sides) {
    const float w = br.x - tl.x, h = br.y - tl.y, lx = w * 0.25f, ly = sides ? h * 0.5f : std::min(h * 0.25f, w * 0.5f);
    auto corner = [&](float x, float y, float dx, float dy, uint32_t c) {
      dl.line(Vec2(x, y), Vec2(x + dx, y), c, th);
      dl.line(Vec2(x, y), Vec2(x, y + dy), c, th);
    };
    corner(tl.x, tl.y, lx, ly, top); corner(br.x, tl.y, -lx, ly, top);
    corner(tl.x, br.y, lx, -ly, bottom); corner(br.x, br.y, -lx, -ly, bottom);
  }

  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    const float maxDist = std::min(chunkRange(m.fval("player-esp-range")), m.fval("player-esp-max-distance"));
    const bool invisibles = m.bval("player-esp-invisibles") && m.bval("player-esp-show-invisibles");
    const std::string mode = m.enumVal("player-esp-box-mode"), style = m.enumVal("player-esp-style");
    const float th = m.fval("player-esp-box-thickness"), round = m.fval("player-esp-box-rounding");
    const uint32_t fill = (uint32_t)(m.fval("player-esp-fill-alpha") * 255.f);
    const bool custom = !m.bval("player-esp-menu-color");

    for (const EntityInfo* ep : nearest(snap, maxDist, (int)m.fval("player-esp-limit"), [&](const EntityInfo& e) {
           return espWants(m, e) && (e.kind == EntKind::Player ? entityShown(snap, e, invisibles) : !e.dead); })) {
      const EntityInfo& e = *ep;
      uint32_t col = custom ? m.cval("player-esp-color") : entityColor(snap, e, m.bval("player-esp-box-color") ? theme::accent() : 0);
      if (e.friend_) col = m.cval("player-esp-friend-color");
      uint32_t low = custom && !e.friend_ && m.bval("player-esp-features-gradient") ? m.cval("player-esp-gradient-color") : col, top = col;
      if (low != col && m.bval("player-esp-animated")) { // the two colors breathe into each other
        const float k = 0.3f - 0.3f * std::cos((float)(nowMs() % 100000) * 0.001f * m.fval("player-esp-animation-speed"));
        top = lerpColor(col, low, k); low = lerpColor(low, col, k);
      }
      Box3 b = entBox(e, 0.f);
      const Vec3 moved = effPos(snap, e) - e.pos; // follow Misplace and Backtrack
      b.mn = b.mn + moved; b.mx = b.mx + moved;
      Vec2 tl, br;
      if (!projBox(snap, b, tl, br)) continue;

      if (m.bval("player-esp-box")) {
        const float r = std::max(round * std::min(br.x - tl.x, br.y - tl.y) * 0.5f, m.fval("player-esp-rounding"));
        const bool flat = mode[0] == '2';
        if (flat && m.bval("player-esp-features-glow")) {
          const int n = 4;
          for (int i = 1; i <= n; i++) {
            const float g = m.fval("player-esp-glow-strength") * (float)i / (float)n;
            dl.rectOutline(tl - Vec2(g, g), br + Vec2(g, g), withAlpha(top, (uint32_t)(0x68 * (n + 1 - i) / n)), m.fval("player-esp-glow-strength") / n, r + g);
          }
        }
        if (mode == "3D outline") drawBox3D(dl, snap, b, top, th);
        else if (mode == "2D outline") {
          if (style != "Box") brackets(dl, tl, br, top, low, th, style == "Brackets");
          else if (low == top) dl.rectOutline(tl, br, top, th, r);
          else outlineGradient(dl, tl, br, top, low, th);
        } else if (m.bval("player-esp-features-fill")) {
          if (flat) fillGradient(dl, tl, br, withAlpha(top, fill), withAlpha(low, fill), r);
          else fillBox(snap, b, dl, withAlpha(top, fill));
        }
      }
      if (e.kind != EntKind::Player) continue;

      if (m.bval("player-esp-health-bar") && m.bval("player-esp-features-health-bar")) healthBar(m, dl, e, tl, br);

      // skeleton: stick figure in the 2D hull
      if (m.bval("player-esp-skeleton")) {
        float w = br.x - tl.x, h = br.y - tl.y;
        Vec2 headC(tl.x + w * 0.5f, tl.y + h * 0.13f);
        dl.circle(headC, h * 0.09f, col, 14, 1.2f);
        Vec2 neck(tl.x + w * 0.5f, tl.y + h * 0.22f);
        Vec2 hip(tl.x + w * 0.5f, tl.y + h * 0.52f);
        dl.line(neck, hip, col, 1.2f);
        // arms and legs swing only while they walk
        const float swing = (e.pos - e.prevPos).length() > 0.02f ? std::sin(nowMs() * 0.008f) * w * 0.12f : 0.f;
        dl.line(neck, Vec2(neck.x - w * 0.42f + swing, hip.y - h * 0.05f), col, 1.f);
        dl.line(neck, Vec2(neck.x + w * 0.42f - swing, hip.y - h * 0.05f), col, 1.f);
        dl.line(hip, Vec2(hip.x - w * 0.24f + swing, br.y), col, 1.f);
        dl.line(hip, Vec2(hip.x + w * 0.24f - swing, br.y), col, 1.f);
      }

      // label on top of the box, the held item in a line of its own
      std::string t = m.bval("player-esp-features-name-tag") ? e.name : "";
      if (m.bval("player-esp-show-armour")) t += (t.empty() ? "Armor " : "  Armor ") + std::to_string((int)e.armor);
      if (m.bval("player-esp-show-armour") && m.bval("player-esp-show-enchants")) t += armorEnchants(e.gear);
      if (m.bval("player-esp-features-distance")) t += (t.empty() ? "" : "  ") + std::to_string((int)snap.self.pos.distTo(e.pos)) + "m";
      const std::string item = m.bval("player-esp-show-held-item") ? handsText(e, m.bval("player-esp-show-enchants")) : "";
      const bool barOnTop = m.bval("player-esp-health-bar") && m.enumVal("player-esp-health-position") == "Top";
      float y = tl.y - (barOnTop ? 9.f : 0.f);
      for (const std::string& line : { item, t }) {
        if (line.empty()) continue;
        Vec2 ts = dl.textSize(line, 12.f);
        dl.rectFilled(Vec2(tl.x - 2.f, y - ts.y - 6.f), Vec2(tl.x + ts.x + 2.f, y - 3.f), 0xAA111111u, 3.f);
        dl.text(Vec2(tl.x, y - ts.y - 5.f), line, col, 12.f);
        y -= ts.y + 5.f;
      }
    }
  }
};
REGISTER_BEHAVIOR(PlayerEspB, "player-esp");
} // namespace

// ================================================================ Chams
namespace {
struct ChamsB : Behavior {
  bool visible(Game& game, const GameSnapshot& snap, const EntityInfo& e) {
    Vec3 to = effPos(snap, e) + Vec3(0, e.size.y * 0.5f, 0);
    const int n = std::min(256, std::max(1, (int)(snap.self.eye.distTo(to) / 0.3f)));
    for (int i = 1; i < n; i++) {
      Vec3 p = snap.self.eye + (to - snap.self.eye) * ((float)i / (float)n);
      if (game.blockAt(p)) return false;
    }
    return true;
  }
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    Game* g = client().game();
    if (!g) return;
    bool through = m.bval("chams-through-blocks");
    bool colored = m.bval("chams-colored-models");
    for (auto& e : snap.entities) {
      if (!entityShown(snap, e, true)) continue;
      if (!through && !visible(*g, snap, e)) continue;
      uint32_t col = colored ? entityColor(snap, e, m.bval("chams-enemy-color") ? theme::accent() : 0) : theme::WHITE;
      Box3 b = entBox(e, 0.f);
      Vec2 tl, br;
      if (!projBox(snap, b, tl, br)) continue;
      dl.rectFilled(tl, br, withAlpha(col, 0x50), 4.f);
      dl.rectOutline(tl, br, withAlpha(col, 0xC0), 1.2f, 4.f);
    }
  }
};
REGISTER_BEHAVIOR(ChamsB, "chams");
} // namespace

// ================================================================ Fireballs
namespace {
struct FireballsB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    uint32_t col = m.cval("fireballs-color");
    float scale = m.fval("fireballs-scale");
    bool arrow = m.enumVal("fireballs-mode") == "Arrow";
    Vec2 c((float)snap.windowW * 0.5f, (float)snap.windowH * 0.5f);

    for (auto& e : snap.entities) {
      if (e.dead || e.kind != EntKind::Fireball) continue;
      float d = distTo(snap, e);
      Vec3 vel = e.pos - e.prevPos;
      Vec3 toUs = (snap.self.pos - e.pos).normalized();
      bool incoming = vel.length() < 0.02f || vel.normalized().dot(toUs) > 0.3f;

      Vec2 sp;
      bool on = w2s(snap, e.pos, sp);
      if (!on || sp.x < 0 || sp.y < 0 || sp.x > snap.windowW || sp.y > snap.windowH) {
        // off screen: clamp the marker to the screen edge, pointing outward
        sp = c + snap.camera().towards(e.pos) * (std::min(c.x, c.y) * 0.85f);
      }
      float s = (10.f + scale * 14.f);
      if (arrow) {
        Vec2 dir = (sp - c);
        dir = dir.length() > 0.01f ? dir.normalized() : Vec2(0, -1);
        Vec2 tip = sp + dir * s;
        Vec2 left = sp + Vec2(-dir.y, dir.x) * s * 0.5f;
        Vec2 right = sp + Vec2(dir.y, -dir.x) * s * 0.5f;
        dl.line(tip, left, col, 2.f);
        dl.line(tip, right, col, 2.f);
        dl.line(left, right, col, 2.f);
      } else {
        dl.circleFilled(sp, s * 0.5f, withAlpha(col, 0x50), col, 20);
      }
      if (m.bval("fireballs-warning-text") && incoming && d < 12.f) {
        dl.text(Vec2(sp.x - 23.f, sp.y - s - 15.f), "Fireball!", 0xA0000000u, 15.f);
        dl.text(Vec2(sp.x - 24.f, sp.y - s - 16.f), "Fireball!", col, 15.f);
      }
    }
  }
};
REGISTER_BEHAVIOR(FireballsB, "fireballs");
} // namespace

// ================================================================ Item ESP
namespace {
struct ItemEspB : Behavior {
  bool wantItem(const Module& m, const std::string& name) {
    if (m.bval("item-esp-emeralds") && contains(name, "emerald")) return true;
    if (m.bval("item-esp-diamonds") && contains(name, "diamond")) return true;
    if (m.bval("item-esp-gold-ingots") && contains(name, "gold_ingot")) return true;
    if (m.bval("item-esp-iron-ingots") && contains(name, "iron_ingot")) return true;
    if (m.bval("item-esp-golden-apples") && contains(name, "golden_apple")) return true;
    if (m.bval("item-esp-weapons") && !contains(name, "pickaxe"))
      for (const char* w : {"sword", "axe", "mace", "trident", "spear", "bow"})
        if (contains(name, w) && !contains(name, "bowl")) return true;
    return false;
  }
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    float maxDist = std::min(chunkRange(m.fval("item-esp-range")), m.fval("item-esp-max-distance"));
    const float size = 12.f * m.fval("item-esp-scale");
    int shown = 0;
    bool fill = m.enumVal("item-esp-mode") == "Fill";
    uint32_t col = theme::accent();
    for (auto& e : snap.items) {
      if (e.dead) continue;
      if (!wantItem(m, e.itemId)) continue;
      if (snap.self.pos.distTo(e.pos) > maxDist || shown++ >= (int)m.fval("item-esp-limit")) continue;
      Box3 b{Vec3(e.pos.x - 0.2f, e.pos.y + 0.1f, e.pos.z - 0.2f), // the game lets the item float above its feet
             Vec3(e.pos.x + 0.2f, e.pos.y + 0.6f, e.pos.z + 0.2f)};
      Vec2 tl, br;
      if (!projBox(snap, b, tl, br)) continue;
      if (fill) dl.rectFilled(tl, br, withAlpha(col, 0x30), 2.f);
      else dl.rectOutline(tl, br, col, 1.2f, 2.f);
      std::string label = e.name;
      if (m.bval("item-esp-show-stack-size") && e.stackCount > 1)
        label += " x" + std::to_string(e.stackCount);
      if (m.bval("item-esp-background")) {
        Vec2 ts = dl.textSize(label, size);
        dl.rectFilled(Vec2(tl.x - 4.f, tl.y - size - 5.f), Vec2(tl.x + ts.x + 4.f, tl.y - size - 1.f + ts.y), m.cval("item-esp-background-color"), 3.f);
      }
      dl.text(Vec2(tl.x, tl.y - size - 3.f), label, theme::TEXT, size);
    }
  }
};
REGISTER_BEHAVIOR(ItemEspB, "item-esp");
} // namespace

// ================================================================ Bed Plates
namespace {
struct BedPlatesB : Behavior {
  // tiny incremental bed scanner (same pattern as block-esp, beds only)
  std::vector<Vec3> beds_;
  Vec3 origin_{1e9f, 1e9f, 1e9f};
  int cursor_ = 0, total_ = 0;
  std::unordered_map<uint64_t, std::string> cover_; // per bed: the blocks around it, most first
  uint64_t nextCover_ = 0;
  static uint64_t cellKey(const Vec3& c) { return ((uint64_t)(uint32_t)(int)c.x << 34) ^ ((uint64_t)((uint32_t)(int)c.z & 0x3FFFFFF) << 8) ^ (uint64_t)((int)c.y & 0xFF); }

  // The shell around both halves. The other half is found next to this one.
  std::string cover(Game& g, const Vec3& cell) {
    std::vector<Vec3> halves{cell};
    for (const Vec3& b : beds_) if (std::fabs((b - cell).length() - 1.f) < 0.1f && b.y == cell.y) halves.push_back(b);
    if (halves.size() > 1 && (halves[1].x < cell.x || halves[1].z < cell.z)) return ""; // the other half says it
    std::vector<std::pair<std::string, int>> found;
    std::vector<Vec3> seen = halves;
    for (const Vec3& h : halves)
      for (const Vec3& o : {Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,0,1), Vec3(0,0,-1), Vec3(0,1,0)}) {
        const Vec3 at = h + o;
        if (std::any_of(seen.begin(), seen.end(), [&](const Vec3& s) { return (s - at).length() < 0.1f; })) continue;
        seen.push_back(at);
        const std::string n = itemText(g.blockNameAt(at + Vec3(0.5f, 0.5f, 0.5f)));
        if (n.empty()) continue;
        auto it = std::find_if(found.begin(), found.end(), [&](auto& f) { return f.first == n; });
        if (it == found.end()) found.push_back({n, 1}); else it->second++;
      }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::string out;
    for (auto& f : found) out += (out.empty() ? "" : ", ") + f.first;
    return out.empty() ? "Open" : out;
  }
  void frame(Module& m, Game& game, const GameSnapshot& snap) override {
    if (!m.enabled.load()) { beds_.clear(); return; }
    if (!snap.inGame) return;
    Vec3 origin(std::floor(snap.self.pos.x), std::floor(snap.self.pos.y), std::floor(snap.self.pos.z));
    if ((origin - origin_).length() > 0.5f) { origin_ = origin; cursor_ = 0; beds_.clear(); }
    int range = 10; // plates only matter nearby
    int side = range * 2 + 1;
    total_ = side * side * side;
    int budget = 1200;
    while (budget-- > 0 && cursor_ < total_) {
      int c = cursor_++;
      int yy = c / (side * side), rem = c % (side * side);
      int zz = rem / side, xx = rem % side;
      Vec3 cell(origin.x + xx - range, origin.y + yy - range, origin.z + zz - range);
      if (game.blockIndexAt(Vec3(cell.x + 0.5f, cell.y + 0.5f, cell.z + 0.5f), kBedBlocks) >= 0 &&
          std::none_of(beds_.begin(), beds_.end(), [&](const Vec3& b) { return b.distToSqr(cell) < 0.1f; }))
        beds_.push_back(cell);
      if (beds_.size() > 256) break;
    }
    if (nowMs() >= nextCover_) {
      nextCover_ = nowMs() + 500;
      cover_.clear();
      // broken beds go, new ones are found by looking again
      beds_.erase(std::remove_if(beds_.begin(), beds_.end(), [&](const Vec3& b) { return game.blockIndexAt(b + Vec3(0.5f, 0.5f, 0.5f), kBedBlocks) < 0; }), beds_.end());
      if (cursor_ >= total_) cursor_ = 0;
      for (const Vec3& b : beds_) cover_[cellKey(b)] = cover(game, b);
    }
  }
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    for (auto& cell : beds_) {
      Box3 b{cell, Vec3(cell.x + 1.f, cell.y + 0.6f, cell.z + 1.f)};
      Vec2 tl, br;
      if (!projBox(snap, b, tl, br)) continue;
      dl.rectFilled(tl, br, 0x33FF5C5Cu, 2.f);
      drawBox3D(dl, snap, b, 0xFFFF5C5Cu, 1.2f);
      // plate: highlighted floor under the bed
      Box3 floor{Vec3(cell.x - 0.1f, cell.y - 0.05f, cell.z - 0.1f),
                 Vec3(cell.x + 1.1f, cell.y, cell.z + 1.1f)};
      Vec2 ftl, fbr;
      if (projBox(snap, floor, ftl, fbr))
        dl.rectFilled(ftl, fbr, withAlpha(theme::accent(), 0x26), 3.f);
      auto it = cover_.find(cellKey(cell));
      Vec2 at;
      if (it == cover_.end() || it->second.empty() || !w2s(snap, cell + Vec3(0.5f, 1.4f, 0.5f), at)) continue;
      const Vec2 ts = dl.textSize(it->second, 13.f);
      dl.rectFilled(Vec2(at.x - ts.x * 0.5f - 4.f, at.y - ts.y - 2.f), Vec2(at.x + ts.x * 0.5f + 4.f, at.y + 2.f), 0xAA111111u, 0.f);
      dl.text(Vec2(at.x - ts.x * 0.5f, at.y - ts.y), it->second, theme::TEXT, 13.f);
    }
  }
};
REGISTER_BEHAVIOR(BedPlatesB, "bed-plates");
} // namespace

// ================================================================ Tracers
namespace {
struct TracersB : Behavior {
  void draw2D(Module& m, const GameSnapshot& snap, DrawList& dl) override {
    if (!m.enabled.load()) return;
    if (!snap.inGame) return;
    std::string mode = m.enumVal("tracers-mode");
    float maxDist = chunkRange(m.fval("tracers-range"));
    bool invisibles = m.bval("tracers-invisibles");
    bool offOnly = m.bval("tracers-off-screen-only");
    bool flash = m.bval("tracers-flash-in-range");
    bool distColor = m.bval("tracers-distance-color");
    float scale = m.fval("tracers-scale");
    Vec2 from = screenBottomCenter(snap);
    uint64_t now = nowMs();

    for (auto& e : snap.entities) {
      if (!entityShown(snap, e, invisibles)) continue;
      if (e.kind != EntKind::Player) continue;
      Vec3 p = effPos(snap, e) + Vec3(0, e.size.y * 0.5f, 0);
      float d = snap.self.pos.distTo(p);
      if (d > maxDist) continue;

      Vec2 sp;
      bool vis = w2s(snap, p, sp);
      bool onScreen = vis && sp.x >= 0 && sp.y >= 0 && sp.x <= (float)snap.windowW && sp.y <= (float)snap.windowH;
      if (offOnly && onScreen) continue;

      uint32_t col = entityColor(snap, e, m.bval("tracers-enemy-color") ? theme::accent() : 0);
      if (distColor) col = lerpColor(theme::RED, theme::GREEN, std::min(1.f, d / 40.f));
      if (flash && d < 6.f) {
        float t = std::sin((float)(now % 300) / 300.f * 6.2831853f) * 0.5f + 0.5f;
        col = lerpColor(col, theme::WHITE, t * 0.7f);
      }

      if (!vis) { // behind us: point to the edge of the screen on that side
        Vec2 c((float)snap.windowW * 0.5f, (float)snap.windowH * 0.5f);
        sp = c + snap.camera().towards(p) * c.length();
      }
      if (mode == "Line") {
        dl.line(from, sp, withAlpha(col, 0xB0), 1.2f);
      } else if (mode == "Arrow") {
        Vec2 dir = sp - from;
        if (dir.length() > 40.f) dir = dir.normalized() * 40.f;
        Vec2 tip = from + dir;
        Vec2 perp = dir.perp().normalized();
        float s = 12.f + scale * 12.f;
        Vec2 base = from + dir * 0.35f; // longer than wide, or the direction is lost
        dl.line(tip, base + perp * (s * 0.5f), col, 2.f);
        dl.line(tip, base - perp * (s * 0.5f), col, 2.f);
        dl.line(base + perp * (s * 0.5f), base - perp * (s * 0.5f), col, 1.f);
      } else { // Indicator
        dl.line(from, sp, withAlpha(col, 0x50), 1.f);
        dl.circleFilled(sp, 5.f + scale * 4.f, withAlpha(col, 0x50), col, 16);
      }
    }
  }
};
REGISTER_BEHAVIOR(TracersB, "tracers");
} // namespace

} // namespace grinch::bh
