// Finder modules: one scanner reads every loaded chunk once, each module shows its own part of it.
#include "modules/basefind_math.h"
#include "modules/world_draw.h"
#include <deque>
#include <unordered_set>

namespace grinch {
namespace {
using namespace worlddraw;
namespace f = finder;

// ---------------------------------------------------------------- the shared scanner
class Scanner {
public:
  uint64_t epoch = 0;                              // changes with the world
  std::unordered_map<uint64_t, f::Facts> facts;    // by chunk, also of chunks that are gone again
  std::vector<a::Chunk> loaded;
  f::Dim dim = f::Dim::Overworld;
  std::string world;                               // "server/minecraft:overworld"
  size_t waiting = 0;
  bool supported = true;
  uint64_t spent = 0, worst = 0, reads = 0;        // microseconds, for the test builds

  void tick(Game& g, const GameSnapshot& s) {
    if (s.time == last_) return; // another module asked in this tick
    last_ = s.time;
    supported = (g.activityCapabilities() & (a::LoadedChunks | a::RedstoneStates)) == (a::LoadedChunks | a::RedstoneStates);
    if (!supported) return;
    const uint64_t w = g.activityWorld();
    if (w != world_) {
      world_ = w; ++epoch; facts.clear(); loaded.clear(); queue_.clear(); lit_.clear(); listAt_ = 0;
      world = g.worldName();
      dim = contains(world, "the_nether") ? f::Dim::Nether : contains(world, "the_end") ? f::Dim::End : f::Dim::Overworld;
    }
    const a::Chunk own = a::chunkOf(pos(s.self.pos));
    if (!listAt_ || s.time - listAt_ >= 500) {
      listAt_ = s.time;
      if (!g.loadedActivityChunks(loaded)) return;
      queue_.clear();
      for (auto c : loaded) {
        auto it = facts.find(a::key(c));
        const uint64_t again = lit_.count(a::key(c)) ? 3000 : 45000;
        if (it == facts.end() || s.time - it->second.at >= again) queue_.push_back({it == facts.end() ? 0 : 1, std::max(std::abs(c.x - own.x), std::abs(c.z - own.z)), c});
      }
      std::sort(queue_.begin(), queue_.end(), [](const Job& p, const Job& q) { return p.seen != q.seen ? p.seen < q.seen : p.distance < q.distance; });
      std::reverse(queue_.begin(), queue_.end()); // the next one is at the back
      if (facts.size() > 40000) for (auto it = facts.begin(); it != facts.end() && facts.size() > 30000;) it = s.time - it->second.at > 60000 ? facts.erase(it) : std::next(it);
    }
    const uint64_t begin = nowUs();
    while (!queue_.empty() && nowUs() - begin < 4000) {
      const a::Chunk c = queue_.back().chunk; queue_.pop_back();
      const uint64_t t0 = nowUs();
      if (!g.readChunkBlocks(c, buffer_)) continue;
      f::Facts now = f::analyze(buffer_, dim, limits, [&](int x, int y, int z) { std::string b = g.blockNameAt(Vec3(x + .5f, y + .5f, z + .5f)); return b.empty() || contains(b, "air"); });
      now.at = s.time;
      const uint64_t k = a::key(c);
      auto old = facts.find(k);
      // a spawner starts to count down as soon as we are near: only the first look from afar tells something
      if (old != facts.end()) now.spawners = old->second.spawners;
      else now.spawners.erase(std::remove_if(now.spawners.begin(), now.spawners.end(), [&](const f::Cell& p) { return s.self.pos.distTo(Vec3(p.x + .5f, p.y + .5f, p.z + .5f)) < 24.f; }), now.spawners.end());
      if (old != facts.end() && old->second.fresh) now.fresh = old->second.fresh;
      // light needs a moment to settle after a change: believe it when it is still there at the next look
      std::vector<f::Cell> sure;
      auto before = lit_.find(k);
      if (before != lit_.end()) for (auto& p : now.hiddenLight) for (auto& q : before->second) if (p.x == q.x && p.y == q.y && p.z == q.z) { sure.push_back(p); break; }
      if (now.hiddenLight.empty()) lit_.erase(k); else if (sure.empty()) lit_[k] = now.hiddenLight; else lit_.erase(k);
      if (sure.empty() && old != facts.end() && !now.hiddenLight.empty()) sure = old->second.hiddenLight;
      now.hiddenLight = std::move(sure);
      facts[k] = std::move(now);
      const uint64_t took = nowUs() - t0; spent += took; worst = std::max(worst, took); reads++;
    }
    waiting = queue_.size();
  }
  void rescan() { facts.clear(); lit_.clear(); listAt_ = 0; }
  bool around(a::Chunk c, int r, bool f::Facts::*what) const {
    for (int x = -r; x <= r; ++x) for (int z = -r; z <= r; ++z) { auto it = facts.find(a::key({c.x + x, c.z + z})); if (it != facts.end() && it->second.*what) return true; }
    return false;
  }
  bool nearVillage(a::Chunk c) const { return around(c, 5, &f::Facts::village); }
  bool nearStructure(a::Chunk c) const { return around(c, 3, &f::Facts::structure); }
  f::Limits limits;
private:
  struct Job { int seen, distance; a::Chunk chunk; };
  std::vector<Job> queue_;
  std::unordered_map<uint64_t, std::vector<f::Cell>> lit_;
  f::ChunkBlocks buffer_;
  uint64_t world_ = ~uint64_t(0), last_ = 0, listAt_ = 0;
};
Scanner& scanner() { static Scanner s; return s; }

// ---------------------------------------------------------------- finds
struct Find {
  std::string key;             // the same find next time
  Vec3 at;
  std::string text;
  std::vector<Box3> boxes;     // drawn around the blocks themselves
  bool chunk = false;          // or the chunk is outlined
};
struct Listed { std::string module; Find find; };
std::map<std::string, std::vector<Find>>& allFinds() { static std::map<std::string, std::vector<Find>> v; return v; }
Vec3 mid(const f::Cell& c) { return Vec3(c.x + .5f, c.y + .5f, c.z + .5f); }
Box3 boxOf(const f::Cell& p, const f::Cell& q) {
  return Box3{Vec3(float(std::min(p.x, q.x)), float(std::min(p.y, q.y)), float(std::min(p.z, q.z))), Vec3(std::max(p.x, q.x) + 1.f, std::max(p.y, q.y) + 1.f, std::max(p.z, q.z) + 1.f)};
}
std::string place3(const Vec3& p) { char t[64]; snprintf(t, sizeof t, "%.0f %.0f %.0f", std::floor(p.x), std::floor(p.y), std::floor(p.z)); return t; }
std::string keyOf(const f::Cell& c) { return std::to_string(c.x) + "," + std::to_string(c.y) + "," + std::to_string(c.z); }

// Shared by every finder: collect once a second, tell about new ones, draw them.
class FinderB : public Behavior {
protected:
  std::vector<Find> finds_;
  std::unordered_set<std::string> told_;
  uint64_t epoch_ = ~uint64_t(0), collectAt_ = 0, alertAt_ = 0;
  int untold_ = 0;
  virtual void collect(Module& m, const GameSnapshot& s, std::vector<Find>& out) = 0;
  virtual bool needsChunks() const { return true; }
  std::string id(const Module& m, const char* k) const { return m.id + "-" + k; }
  bool on(const Module& m, const char* k) const { return m.bval(id(m, k).c_str()); }
  float num(const Module& m, const char* k) const { return m.fval(id(m, k).c_str()); }
public:
  void onEnable(Module&) override { finds_.clear(); told_.clear(); collectAt_ = alertAt_ = 0; untold_ = 0; epoch_ = ~uint64_t(0); }
  void onDisable(Module& m) override { finds_.clear(); allFinds().erase(m.id); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!s.inGame) return;
    Scanner& sc = scanner();
    sc.tick(g, s);
    if (epoch_ != sc.epoch) { epoch_ = sc.epoch; finds_.clear(); told_.clear(); untold_ = 0; }
    if (needsChunks() && !sc.supported) return;
    if (collectAt_ && s.time - collectAt_ < 1000) return;
    collectAt_ = s.time;
    std::vector<Find> next;
    collect(m, s, next);
    std::sort(next.begin(), next.end(), [&](const Find& p, const Find& q) { return p.at.distToSqr(s.self.pos) < q.at.distToSqr(s.self.pos); });
    const Find* fresh = nullptr;
    for (const auto& n : next) if (told_.insert(n.key).second) { untold_++; if (!fresh) fresh = &n; log(m, n); }
    if (told_.size() > 50000) told_.clear();
    if (fresh && (!alertAt_ || s.time - alertAt_ >= 3000)) {
      alertAt_ = s.time;
      std::string more = untold_ > 1 ? "  (+" + std::to_string(untold_ - 1) + " more)" : "";
      notify(g, m.name + ": " + fresh->text + "  at " + place3(fresh->at) + more, m.cval(id(m, "color").c_str()), on(m, "chat"), on(m, "popup"), on(m, "sound"));
      untold_ = 0;
    }
    finds_ = std::move(next);
    allFinds()[m.id] = finds_;
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled || !s.inGame || s.onScreen) return;
    const uint32_t color = opacity(m.cval(id(m, "color").c_str()), 255);
    const float range = num(m, "range");
    const bool tracers = on(m, "tracers"), labels = on(m, "labels");
    int drawn = 0, named = 0;
    for (const auto& n : finds_) { // nearest first
      const float d = n.at.distTo(s.self.pos);
      if (d > range || ++drawn > 200) break;
      if (n.chunk) tile(dl, s, a::chunkOf(pos(n.at)), n.at.y, color, true, true);
      for (const auto& b : n.boxes) bh::drawBox3D(dl, s, b, color, 1.4f);
      Vec2 p;
      if (!w2s(s, n.at, p) || std::abs(p.x) > 20000 || std::abs(p.y) > 20000) continue;
      if (tracers) dl.line({s.windowW * .5f, s.windowH * .5f}, p, opacity(color, 150), 1);
      if (labels && ++named <= 30) label(dl, p, n.text + "  /  " + std::to_string(int(d)) + " m", theme::text(), 12);
    }
  }
  static void log(const Module& m, const Find& n) {
    const Module* list = client().mm().byId("find-list");
    if (!list || !list->enabled.load() || !list->bval("find-list-file")) return;
    static int lines = 0;
    if (++lines > 5000) return; // per game start
    char when[32]; std::time_t t = std::time(nullptr); std::strftime(when, sizeof when, "%Y-%m-%d %H:%M", std::localtime(&t));
    if (FILE* file = openFile(dataDir() / "finds.txt", "a")) {
      std::fprintf(file, "%s | %s | %s | %s | %s\n", when, scanner().world.c_str(), m.name.c_str(), place3(n.at).c_str(), n.text.c_str());
      std::fclose(file);
    }
  }
};

float evidenceOf(a::Chunk c) { // 0..1 for Base Chance
  auto it = scanner().facts.find(a::key(c));
  if (it == scanner().facts.end()) return 0.f;
  const f::Facts& x = it->second;
  if (scanner().nearStructure(c)) return std::min(1.f, x.sureScore / 20.f);
  return std::min(1.f, std::max(x.strongScore / 20.f, x.village ? 0.f : f::storageCount(x) / 12.f));
}

struct BaseFinderB : FinderB {
  void collect(Module& m, const GameSnapshot&, std::vector<Find>& out) override {
    const float min = num(m, "score");
    for (auto& e : scanner().facts) {
      const f::Facts& x = e.second;
      if (x.strong.empty() && x.weak.size() < 3) continue;
      const bool plain = !on(m, "structures");
      const float score = plain ? x.strongScore + 1.5f * x.weak.size() : f::baseScore(x, scanner().nearVillage(x.chunk), scanner().nearStructure(x.chunk));
      if (score < min) continue;
      out.push_back({"b" + std::to_string(e.first), mid(x.baseAt), "Score " + std::to_string(int(score)) + ": " + f::summary(x.strong.empty() ? x.weak : x.strong, 3), {}, true});
    }
  }
};
struct StashFinderB : FinderB {
  void collect(Module& m, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) {
      const int n = f::storageCount(e.second);
      auto sh = e.second.storage.find("shulker box");
      const float least = num(m, "count") * (n && on(m, "structures") && scanner().nearStructure(e.second.chunk) ? 4 : 1); // those come with chests of their own
      if (n >= least || (on(m, "shulkers") && sh != e.second.storage.end() && scanner().dim != f::Dim::End))
        out.push_back({"s" + std::to_string(e.first), mid(e.second.storageAt), f::summary(e.second.storage, 3), {}, true});
    }
  }
};
struct TunnelFinderB : FinderB {
  void useLimits(Module& m) {
    f::Limits l; l.hole = int(num(m, "hole-length")); l.tunnel = int(num(m, "tunnel-length")); l.stairs = int(num(m, "stairs-length"));
    f::Limits& now = scanner().limits;
    if (now.hole == l.hole && now.tunnel == l.tunnel && now.stairs == l.stairs) return;
    now = l; scanner().rescan();
  }
  void collect(Module& m, const GameSnapshot&, std::vector<Find>& out) override {
    useLimits(m);
    auto put = [&](const char* what, char k, const f::Span& p, int n) {
      Box3 b = boxOf(p.a, p.b);
      out.push_back({k + keyOf(p.a), (b.mn + b.mx) * .5f, std::string(what) + " " + std::to_string(n), {b}, false});
    };
    for (auto& e : scanner().facts) {
      if (on(m, "holes")) for (auto& p : e.second.holes) put("Hole", 'h', p, p.b.y - p.a.y + 1);
      if (on(m, "tunnels")) for (auto& p : e.second.tunnels) put("Tunnel", 't', p, std::abs(p.b.x - p.a.x) + std::abs(p.b.z - p.a.z) + 1);
      if (on(m, "stairs")) for (auto& p : e.second.stairs) put("Stairs", 'r', p, std::abs(p.b.x - p.a.x) + std::abs(p.b.z - p.a.z) + 1);
    }
  }
};
struct CaveTracesB : FinderB {
  void collect(Module& m, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) {
      const auto& t = e.second.traces;
      if (t.empty() || int(t.size()) < int(num(m, "count"))) continue;
      Find n{"c" + std::to_string(e.first), mid(t.front()), std::to_string(t.size()) + (t.size() == 1 ? " trace" : " traces"), {}, false};
      for (auto& c : t) n.boxes.push_back(boxOf(c, c));
      out.push_back(std::move(n));
    }
  }
};
struct PortalFinderB : FinderB {
  void collect(Module&, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) for (auto& p : e.second.portals) {
      Box3 b = boxOf(p.a, p.b);
      const bool lit = p.a.x == p.b.x && p.a.y == p.b.y && p.a.z == p.b.z;
      out.push_back({"p" + keyOf(p.a), (b.mn + b.mx) * .5f, lit ? "Lit portal" : "Portal frame", {b}, false});
    }
  }
};
struct SpawnerFinderB : FinderB {
  void collect(Module&, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) for (auto& p : e.second.spawners) out.push_back({"w" + keyOf(p), mid(p), "Used spawner", {boxOf(p, p)}, false});
  }
};
struct GrowthFinderB : FinderB {
  void collect(Module& m, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) {
      const f::Facts& x = e.second;
      const int share = x.kelp ? x.kelpGrown * 100 / x.kelp : 0;
      if (on(m, "kelp") && x.kelp >= 4 && share >= int(num(m, "share")))
        out.push_back({"k" + std::to_string(e.first), mid(x.growthAt), "Kelp " + std::to_string(share) + "% grown", {}, true});
      else if (on(m, "honey") && x.honey) out.push_back({"k" + std::to_string(e.first), mid(x.growthAt), "Honey in the nest", {}, true});
    }
  }
};
struct HiddenLightB : FinderB {
  void collect(Module&, const GameSnapshot&, std::vector<Find>& out) override {
    for (auto& e : scanner().facts) {
      const auto& t = e.second.hiddenLight;
      if (t.empty()) continue;
      Find n{"l" + std::to_string(e.first), mid(t.front()), std::to_string(t.size()) + (t.size() == 1 ? " hidden light" : " hidden lights"), {}, false};
      for (auto& c : t) n.boxes.push_back(boxOf(c, c));
      out.push_back(std::move(n));
    }
  }
};
struct EntityTracesB : FinderB {
  bool needsChunks() const override { return false; }
  void collect(Module& m, const GameSnapshot& s, std::vector<Find>& out) override {
    std::map<std::pair<uint64_t, std::string>, std::pair<int, Vec3>> crowd;
    const bool end = scanner().dim == f::Dim::End;
    auto put = [&](const EntityInfo& e, const std::string& text) {
      Box3 b = bh::entBox(e, .05f);
      out.push_back({"e" + std::to_string(e.id), (b.mn + b.mx) * .5f, text, {b}, false});
    };
    for (const auto& e : s.entities) {
      if (e.dead || e.kind == EntKind::Player) continue;
      std::string t = e.typeName; if (startsWith(t, "minecraft:")) t = t.substr(10);
      const bool frame = t == "item_frame" || t == "glow_item_frame" || t == "painting";
      if (frame) { if (on(m, "frames") && !end) put(e, t == "painting" ? "Painting" : "Item frame"); }
      else if (t == "armor_stand" || t == "leash_knot") { if (on(m, "frames")) put(e, t == "armor_stand" ? "Armor stand" : "Lead"); }
      else if (contains(t, "_boat") || contains(t, "_raft") || t == "minecart" || t == "hopper_minecart" || t == "furnace_minecart" || t == "tnt_minecart") { if (on(m, "vehicles")) put(e, contains(t, "minecart") ? "Minecart" : "Boat"); }
      else if (!e.customName.empty() && on(m, "named")) put(e, "Named: " + e.customName);
      else if (e.kind == EntKind::Passive || t == "villager") { auto& c = crowd[{a::key(a::chunkOf(pos(e.pos))), t}]; c.first++; c.second = e.pos; }
    }
    if (on(m, "crowds")) for (auto& c : crowd) if (c.second.first >= int(num(m, "crowd"))) {
      std::string t = c.first.second; std::replace(t.begin(), t.end(), '_', ' ');
      out.push_back({"g" + std::to_string(c.first.first) + t, c.second.second, std::to_string(c.second.first) + "x " + t, {}, true});
    }
  }
};

// New Chunks draws the ground instead of single finds
struct NewChunksB : Behavior {
  int fresh_ = 0, old_ = 0;
  void onDisable(Module& m) override { m.hudW = m.hudH = 0; }
  void tick(Module&, Game& g, const GameSnapshot& s) override {
    if (!s.inGame) return;
    scanner().tick(g, s);
    fresh_ = old_ = 0;
    for (auto& e : scanner().facts) { fresh_ += e.second.fresh > 0; old_ += e.second.fresh < 0; }
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled || !s.inGame) return;
    const uint32_t cNew = m.cval("new-chunks-new-color"), cOld = m.cval("new-chunks-old-color");
    const int show = m.ival("new-chunks-show"), radius = int(m.fval("new-chunks-range"));
    if (!s.onScreen) {
      const a::Chunk own = a::chunkOf(pos(s.self.pos));
      for (int x = -radius; x <= radius; ++x) for (int z = -radius; z <= radius; ++z) {
        auto it = scanner().facts.find(a::key({own.x + x, own.z + z}));
        if (it == scanner().facts.end() || !it->second.fresh) continue;
        const bool isNew = it->second.fresh > 0;
        if (show == (isNew ? 2 : 1)) continue;
        tile(dl, s, it->second.chunk, m.fval("new-chunks-height"), isNew ? cNew : cOld, false, false);
      }
    }
    if (m.bval("new-chunks-status") && bh::hudbox::shown(m)) {
      auto p = card(m, s, dl, cOld, "New Chunks", 210, 58, 330);
      dl.text(p + Vec2(12, 34), !scanner().supported ? "No chunk data" : std::to_string(fresh_) + " new  /  " + std::to_string(old_) + " old", theme::textDim(), 12);
    } else m.hudW = m.hudH = 0;
  }
};

struct FindListB : Behavior {
  std::vector<Listed> near_;
  uint64_t at_ = 0;
  void onDisable(Module& m) override { near_.clear(); m.hudW = m.hudH = 0; }
  void tick(Module& m, Game&, const GameSnapshot& s) override {
    if (!s.inGame) { near_.clear(); return; }
    if (at_ && s.time - at_ < 500) return;
    at_ = s.time; near_.clear();
    for (auto& e : allFinds()) if (Module* from = client().mm().byId(e.first.c_str())) for (size_t i = 0; i < e.second.size() && i < 12; ++i) near_.push_back({from->name, e.second[i]});
    std::sort(near_.begin(), near_.end(), [&](const Listed& p, const Listed& q) { return p.find.at.distToSqr(s.self.pos) < q.find.at.distToSqr(s.self.pos); });
    if (near_.size() > size_t(m.fval("find-list-lines"))) near_.resize(size_t(m.fval("find-list-lines")));
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled || !s.inGame || !bh::hudbox::shown(m)) { m.hudW = m.hudH = 0; return; }
    const float w = 380, h = 40.f + 17.f * std::max<size_t>(1, near_.size());
    auto p = card(m, s, dl, m.cval("find-list-color"), "Finds" + (scanner().waiting ? "  (" + std::to_string(scanner().waiting) + " chunks to go)" : std::string()), w, h, 290, (float)s.windowW - w - 16);
    if (near_.empty()) dl.text(p + Vec2(12, 34), "Nothing yet. Turn on the finders you want.", theme::textDim(), 12);
    for (size_t i = 0; i < near_.size(); ++i) {
      std::string left = place3(near_[i].find.at), right = near_[i].module + ": " + near_[i].find.text;
      while (right.size() > 4 && dl.textSize(right, 12).x > w - 150) right.erase(right.size() - 4), right += "...";
      dl.text(p + Vec2(12, 34 + 17.f * i), left, theme::text(), 12);
      dl.text(p + Vec2(136, 34 + 17.f * i), right, theme::textDim(), 12);
    }
  }
};

// ---------------------------------------------------------------- Base Chance
struct BaseChanceB : Behavior {
  f::StayMap map_;
  std::vector<f::Spot> spots_;
  std::unordered_set<uint64_t> told_;
  std::string world_;
  uint64_t epoch_ = ~uint64_t(0), last_ = 0, rankAt_ = 0, savedAt_ = 0;
  bool dirty_ = false, resetArmed_ = false;
  bh::KeyEdge reset_;
  static fs::path file(const std::string& world) {
    std::string n; for (unsigned char c : world) n += std::isalnum(c) || c == '.' || c == '-' ? char(c) : '_';
    if (n.size() > 60) n.resize(60);
    char hash[20]; uint64_t h = 1469598103934665603ull; for (unsigned char c : world) h = (h ^ c) * 1099511628211ull;
    snprintf(hash, sizeof hash, "-%08x", unsigned(h ^ (h >> 32)));
    return dataDir() / "basechance" / (n + hash + ".json");
  }
  void save() { if (dirty_ && !world_.empty()) writeFile(file(world_), map_.save()); dirty_ = false; }
  void onEnable(Module&) override { map_.clear(); spots_.clear(); told_.clear(); world_.clear(); epoch_ = ~uint64_t(0); last_ = rankAt_ = 0; dirty_ = false; }
  void onDisable(Module& m) override { save(); map_.clear(); spots_.clear(); allFinds().erase(m.id); m.hudW = m.hudH = 0; }
  void frame(Module& m, Game&, const GameSnapshot& s) override { if (m.enabled && !s.inGame && dirty_) save(); }
  void tick(Module& m, Game& g, const GameSnapshot& s) override {
    if (!s.inGame) return;
    Scanner& sc = scanner();
    sc.tick(g, s);
    if (epoch_ != sc.epoch) {
      save(); map_.clear(); spots_.clear(); told_.clear();
      epoch_ = sc.epoch; world_ = sc.world; last_ = 0;
      if (!world_.empty()) map_.load(readFile(file(world_)));
    }
    if (reset_.pressed(m.kval("base-chance-reset"))) { map_.clear(); spots_.clear(); told_.clear(); dirty_ = true; client().notify("Base Chance: cleared for this world"); }
    const double seconds = last_ && s.time > last_ ? std::min<uint64_t>(s.time - last_, 1000) / 1000.0 : 0;
    last_ = s.time;
    const int64_t now = std::time(nullptr);
    if (seconds > 0) for (const auto& e : s.entities) {
      if (e.kind != EntKind::Player || e.dead || !e.inTab || e.bot || bh::isBotMarked(e.handle) || e.name.empty()) continue; // NPCs are not in the tab list
      if ((e.friend_ && !m.bval("base-chance-friends")) || e.tabGameMode == 3) continue;
      map_.see(e.name, a::chunkOf(pos(e.pos)), e.pos.y, seconds, now);
      dirty_ = true;
    }
    if (dirty_ && s.time - savedAt_ >= 30000) { savedAt_ = s.time; save(); }
    if (rankAt_ && s.time - rankAt_ < 1000) return;
    rankAt_ = s.time;
    spots_ = map_.spots(m.fval("base-chance-full"), m.fval("base-chance-min-minutes"), m.bval("base-chance-blocks") ? evidenceOf : std::function<float(a::Chunk)>());
    const float least = m.fval("base-chance-min-chance") / 100.f;
    spots_.erase(std::remove_if(spots_.begin(), spots_.end(), [&](const f::Spot& p) { return p.chance < least; }), spots_.end());
    std::vector<Find> finds;
    for (auto& p : spots_) {
      Find n{"q" + std::to_string(a::key(p.chunk)), at(p), text(p), {}, true};
      if (p.chance * 100 >= m.fval("base-chance-alert") && told_.insert(a::key(p.chunk)).second) {
        notify(g, "Base Chance: " + n.text + "  at " + place3(n.at), m.cval("base-chance-color"), m.bval("base-chance-chat"), m.bval("base-chance-popup"), m.bval("base-chance-sound"));
        FinderB::log(m, n);
      }
      finds.push_back(std::move(n));
    }
    allFinds()[m.id] = std::move(finds);
  }
  static Vec3 at(const f::Spot& p) { return Vec3(p.chunk.x * 16.f + 8, p.y, p.chunk.z * 16.f + 8); }
  static std::string span(double sec) { return sec < 60 ? std::to_string(int(sec)) + "s" : sec < 3600 ? std::to_string(int(sec / 60)) + "m" : std::to_string(int(sec / 3600)) + "h " + std::to_string(int(sec / 60) % 60) + "m"; }
  static std::string text(const f::Spot& p) {
    return std::to_string(int(p.chance * 100 + .5f)) + "%  " + p.player + "  " + span(p.seconds) + "  " + std::to_string(p.visits) + (p.visits == 1 ? " visit" : " visits") + (p.players > 1 ? "  " + std::to_string(p.players) + " players" : "");
  }
  void draw2D(Module& m, const GameSnapshot& s, DrawList& dl) override {
    if (!m.enabled || !s.inGame) return;
    const uint32_t color = opacity(m.cval("base-chance-color"), 255);
    if (!s.onScreen) for (size_t i = 0; i < spots_.size() && i < 40; ++i) {
      const auto& p = spots_[i];
      const Vec3 c = at(p);
      const float d = c.distTo(s.self.pos);
      if (d > m.fval("base-chance-range")) continue;
      for (int x = -1; x <= 1; ++x) for (int z = -1; z <= 1; ++z) tile(dl, s, {p.chunk.x + x, p.chunk.z + z}, p.y, color, false, !x && !z);
      auto top = pos(c); top.y += 60; worldLine(dl, s, pos(c), top, opacity(color, 200), 2);
      Vec2 q;
      if (!w2s(s, c, q) || std::abs(q.x) > 20000 || std::abs(q.y) > 20000) continue;
      if (m.bval("base-chance-tracers")) dl.line({s.windowW * .5f, s.windowH * .5f}, q, opacity(color, 150), 1);
      if (m.bval("base-chance-labels")) label(dl, q, text(p) + "  /  " + std::to_string(int(d)) + " m", theme::text(), 12);
    }
    if (!m.bval("base-chance-status") || !bh::hudbox::shown(m)) { m.hudW = m.hudH = 0; return; }
    const size_t n = std::min<size_t>(spots_.size(), 6);
    auto p = card(m, s, dl, color, "Base Chance", 400, 40.f + 17.f * std::max<size_t>(1, n), 118, (float)s.windowW - 416);
    if (!n) dl.text(p + Vec2(12, 34), map_.empty() ? "No other player seen here yet" : "Watching, nobody stayed long enough yet", theme::textDim(), 12);
    for (size_t i = 0; i < n; ++i) {
      dl.text(p + Vec2(12, 34 + 17.f * i), std::to_string(spots_[i].chunk.x * 16 + 8) + " " + std::to_string(spots_[i].chunk.z * 16 + 8), theme::text(), 12);
      dl.text(p + Vec2(120, 34 + 17.f * i), text(spots_[i]), theme::textDim(), 12);
    }
  }
};
template<class T> std::unique_ptr<Behavior> make() { return std::make_unique<T>(); }

std::vector<Setting> finderSettings(const std::string& id, uint32_t color, std::vector<Setting> own, float range = 256) {
  auto k = [&](const char* s) { return id + "-" + s; };
  own.push_back(Setting::Float(k("range"), "Range", range, 16, 1024, 16, 0, "Draws finds up to this many blocks away"));
  own.push_back(Setting::Bool(k("labels"), "Labels", true));
  own.push_back(Setting::Bool(k("tracers"), "Tracers", false, "Draw a line to each find"));
  own.push_back(Setting::Bool(k("chat"), "Chat", true, "Writes finds to your own chat only, nobody else sees them"));
  own.push_back(Setting::Bool(k("popup"), "Pop-Up", false));
  own.push_back(Setting::Bool(k("sound"), "Sound", false));
  own.push_back(Setting::Color(k("color"), "Color", color));
  return own;
}
} // namespace

void finderRescan() { scanner().rescan(); }
std::string finderReport() { // test builds: everything found so far
  const Scanner& s = scanner();
  int fresh = 0, old = 0, bells = 0, built = 0; for (auto& e : s.facts) { fresh += e.second.fresh > 0; old += e.second.fresh < 0; bells += e.second.village; built += e.second.structure; }
  std::string o = s.world + " bells " + std::to_string(bells) + " structures " + std::to_string(built) + " chunks " + std::to_string(s.facts.size()) + "/" + std::to_string(s.loaded.size()) + " waiting " + std::to_string(s.waiting) + " new " + std::to_string(fresh) + " old " + std::to_string(old) +
    " avg " + std::to_string(s.reads ? s.spent / s.reads : 0) + "us max " + std::to_string(s.worst) + "us";
  for (auto& m : allFinds()) { o += "\n   " + m.first + " " + std::to_string(m.second.size()); for (size_t i = 0; i < m.second.size() && i < 9; ++i) o += " | " + place3(m.second[i].at) + " " + m.second[i].text; }
  return o;
}

void register_finder_modules(ModuleManager& mm) {
  if (mm.byId("base-finder")) return;
  auto add = [&](const char* id, const char* name, const char* desc, Behavior::Factory f, std::vector<Setting> set) {
    Behavior::registerBehavior(id, f);
    mm.add(Module(id, name, desc, Category::Finder, Behavior::create(id), std::move(set)));
  };
  add("base-chance", "Base Chance", "Watches where other players spend their time. The longer and the more often they stay, the higher the chance of a base there.", make<BaseChanceB>, {
    Setting::Float("base-chance-full", "Minutes for 90%", 20, 2, 120, 1, 0, "A player who spent this long at one place makes it 90%"),
    Setting::Float("base-chance-min-minutes", "Min Minutes", 1, .5f, 30, .5f, 1, "Shorter stays are only counted, not shown"),
    Setting::Float("base-chance-min-chance", "Min Chance", 10, 0, 95, 5, 0, "Hides places below this chance"),
    Setting::Float("base-chance-alert", "Alert Chance", 50, 5, 99, 1, 0, "Tells you once when a place gets this likely"),
    Setting::Bool("base-chance-blocks", "Use Blocks", true, "Chests, shulkers and machines nearby raise the chance"),
    Setting::Bool("base-chance-friends", "Count Friends", false),
    Setting::Key("base-chance-reset", "Clear Key", 0, "Forgets every stay in this world and dimension"),
    Setting::Bool("base-chance-status", "Status HUD", true),
    Setting::Float("base-chance-range", "Range", 2048, 64, 8192, 64, 0, "Draws places up to this many blocks away"),
    Setting::Bool("base-chance-labels", "Labels", true), Setting::Bool("base-chance-tracers", "Tracers", false),
    Setting::Bool("base-chance-chat", "Chat", true, "Your own chat only"), Setting::Bool("base-chance-popup", "Pop-Up", true), Setting::Bool("base-chance-sound", "Sound", false),
    Setting::Color("base-chance-color", "Color", 0xFFFFC7A8u)});
  add("base-finder", "Base Finder", "Scores every loaded chunk by blocks that only players place", make<BaseFinderB>, finderSettings("base-finder", 0xFFFFB3C1u, {
    Setting::Float("base-finder-score", "Min Score", 10, 3, 60, 1, 0, "Higher = fewer and surer finds"),
    Setting::Bool("base-finder-structures", "Ignore Structures", true, "Villages, trial chambers, ancient cities and so on count much less")}));
  add("stash-finder", "Stash Finder", "Finds chunks with many chests, barrels, hoppers or shulker boxes", make<StashFinderB>, finderSettings("stash-finder", 0xFFFFE3A8u, {
    Setting::Float("stash-finder-count", "Min Storage", 6, 1, 60, 1, 0, "This many storage blocks in one chunk"),
    Setting::Bool("stash-finder-shulkers", "Any Shulker", true, "One shulker box is enough"),
    Setting::Bool("stash-finder-structures", "Ignore Structures", true, "Trial chambers and the like need four times as much")}));
  add("new-chunks", "New Chunks", "Shows which chunks were just generated and which somebody loaded before you", make<NewChunksB>, {
    Setting::Enum("new-chunks-show", "Show", {"Both", "New", "Old"}, 0, "A trail of old chunks through new ones is somebody's way"),
    Setting::Float("new-chunks-range", "Range", 12, 2, 32, 1, 0, "In chunks"),
    Setting::Float("new-chunks-height", "Height", 63, -64, 320, 1, 0),
    Setting::Bool("new-chunks-status", "Status HUD", true),
    Setting::Color("new-chunks-new-color", "New Color", 0xFFFFB3B3u), Setting::Color("new-chunks-old-color", "Old Color", 0xFFB3E5C0u)});
  add("tunnel-finder", "Tunnel Finder", "Finds dug holes, 1x2 tunnels and staircases", make<TunnelFinderB>, finderSettings("tunnel-finder", 0xFFB8D8FFu, {
    Setting::Bool("tunnel-finder-holes", "Holes", true, "1x1 shafts straight down"), Setting::Float("tunnel-finder-hole-length", "Hole Depth", 12, 3, 40, 1, 0),
    Setting::Bool("tunnel-finder-tunnels", "Tunnels", true, "1 wide and 2 high"), Setting::Float("tunnel-finder-tunnel-length", "Tunnel Length", 8, 4, 16, 1, 0, "Within one chunk"),
    Setting::Bool("tunnel-finder-stairs", "Stairs", true), Setting::Float("tunnel-finder-stairs-length", "Stairs Length", 6, 4, 16, 1, 0, "Within one chunk")}, 128));
  add("cave-traces", "Cave Traces", "Finds single blocks somebody mined or removed inside caves", make<CaveTracesB>, finderSettings("cave-traces", 0xFFD5C8FFu, {
    Setting::Float("cave-traces-count", "Min Traces", 5, 1, 20, 1, 0, "In one chunk. A few also appear naturally")}, 128));
  add("portal-finder", "Portal Finder", "Finds lit Nether portals and unlit frames, but not ruins", make<PortalFinderB>, finderSettings("portal-finder", 0xFFE0B8FFu, {}));
  add("spawner-finder", "Spawner Finder", "Finds mob spawners that somebody was near before you", make<SpawnerFinderB>, finderSettings("spawner-finder", 0xFFFFD0E8u, {}));
  add("growth-finder", "Growth Finder", "Finds kelp and bee nests that only change while players stay nearby", make<GrowthFinderB>, finderSettings("growth-finder", 0xFFC8F0B8u, {
    Setting::Bool("growth-finder-kelp", "Kelp", true), Setting::Float("growth-finder-share", "Min Grown", 40, 5, 100, 5, 0, "Percent of the kelp in a chunk that has grown"),
    Setting::Bool("growth-finder-honey", "Honey", true)}));
  add("hidden-light", "Hidden Light", "Finds light without a lamp: some servers hide the block but still send its light", make<HiddenLightB>, finderSettings("hidden-light", 0xFFFFF3B0u, {}));
  add("entity-traces", "Entity Traces", "Finds item frames, named mobs, boats, carts and animal farms", make<EntityTracesB>, finderSettings("entity-traces", 0xFFB8F0E8u, {
    Setting::Bool("entity-traces-frames", "Decoration", true, "Item frames, paintings, armor stands and leads"), Setting::Bool("entity-traces-vehicles", "Boats and Carts", true),
    Setting::Bool("entity-traces-named", "Named Mobs", true), Setting::Bool("entity-traces-crowds", "Animal Farms", true),
    Setting::Float("entity-traces-crowd", "Farm Size", 10, 3, 60, 1, 0, "This many of one animal in one chunk")}));
  add("find-list", "Find List", "Lists the nearest finds of every finder that is on", make<FindListB>, {
    Setting::Float("find-list-lines", "Lines", 8, 3, 20, 1, 0), Setting::Bool("find-list-file", "Save to File", true, "Also writes them to finds.txt in the Grinch folder"),
    Setting::Color("find-list-color", "Color", 0xFFD8D8FFu)});
}
} // namespace grinch
