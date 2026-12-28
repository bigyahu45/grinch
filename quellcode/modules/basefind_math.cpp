#include "modules/basefind_math.h"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace grinch::finder {
namespace {
bool ends(const std::string& s, const char* e) { size_t n = std::char_traits<char>::length(e); return s.size() >= n && s.compare(s.size() - n, n, e) == 0; }
bool has(const std::string& s, const char* e) { return s.find(e) != std::string::npos; }

struct Kind { int strong = 0; std::string weak, storage; bool air = false, cave = false, soft = false; };
Kind kindOf(const BlockInfo& b, Dim dim) {
  static const std::unordered_map<std::string, int> strong = {
    {"beacon", 10}, {"conduit", 8}, {"netherite_block", 10}, {"enchanting_table", 6}, {"ender_chest", 5}, {"hopper", 4}, {"observer", 4},
    {"crafter", 5}, {"comparator", 3}, {"repeater", 2}, {"piston", 3}, {"sticky_piston", 3}, {"respawn_anchor", 6}, {"lodestone", 5},
    {"slime_block", 4}, {"honey_block", 4}, {"emerald_block", 5}, {"diamond_block", 5}, {"iron_block", 3}, {"gold_block", 2}, {"scaffolding", 4},
    {"anvil", 4}, {"chipped_anvil", 4}, {"damaged_anvil", 4}, {"jukebox", 3}, {"note_block", 2}, {"redstone_lamp", 3}, {"daylight_detector", 3},
    {"player_head", 4}, {"player_wall_head", 4}, {"dropper", 3}, {"dispenser", 3}, {"dried_kelp_block", 4}, {"target", 3}, {"powered_rail", 3},
    {"detector_rail", 3}, {"activator_rail", 3}, {"sponge", 3}, {"nether_portal", 4}, {"redstone_block", 3}, {"redstone_wire", 2}, {"cobbled_deepslate", 1}};
  static const std::unordered_map<std::string, const char*> weak = {
    {"crafting_table", "crafting table"}, {"furnace", "furnace"}, {"blast_furnace", "furnace"}, {"smoker", "furnace"}, {"chest", "chest"},
    {"trapped_chest", "chest"}, {"barrel", "barrel"}, {"torch", "torch"}, {"wall_torch", "torch"}, {"ladder", "ladder"}, {"glass", "glass"},
    {"glass_pane", "glass"}, {"bookshelf", "bookshelf"}, {"lantern", "lantern"}, {"campfire", "campfire"}, {"composter", "composter"}, {"cauldron", "cauldron"},
    {"water_cauldron", "cauldron"}, {"lava_cauldron", "cauldron"}, {"brewing_stand", "brewing stand"}, {"grindstone", "grindstone"}, {"smithing_table", "smithing table"},
    {"lectern", "lectern"}, {"loom", "loom"}, {"stonecutter", "stonecutter"}, {"farmland", "farmland"}, {"hay_block", "hay"}, {"rail", "rail"}, {"lever", "lever"}, {"tnt", "tnt"}};
  Kind k;
  const std::string& n = b.name;
  k.cave = n == "cave_air";
  k.air = k.cave || n == "air" || n == "void_air";
  if (k.air) return k;
  k.soft = has(n, "leaves") || has(n, "vine") || has(n, "bamboo") || n == "water" || n == "lava" || n == "bubble_column" || has(n, "kelp") || has(n, "seagrass") ||
           (has(n, "grass") && n != "grass_block") || has(n, "torch") || (has(n, "dripstone") && n != "dripstone_block") || n == "snow" || n == "glow_lichen" || has(n, "fern") || n == "cobweb" ||
           n == "powder_snow" || n == "sugar_cane" || n == "cactus" || has(n, "_log") || has(n, "_stem") || has(n, "mushroom") || has(n, "roots") || has(n, "chorus") || n == "fire" || has(n, "rail");
  auto it = strong.find(n);
  if (it != strong.end()) k.strong = it->second;
  else if (ends(n, "shulker_box")) k.strong = 6;
  else if (ends(n, "_concrete")) k.strong = 3;
  else if (ends(n, "_concrete_powder")) k.strong = 2;
  else if (n == "end_rod" && dim != Dim::End) k.strong = 3;
  else if (n == "deepslate" && (has(b.props, "axis=x") || has(b.props, "axis=z"))) k.strong = 3; // the world only makes upright deepslate
  auto w = weak.find(n);
  if (w != weak.end()) k.weak = w->second;
  else if (ends(n, "_bed")) k.weak = "bed";
  else if (ends(n, "_door")) k.weak = "door";
  else if (ends(n, "_sign")) k.weak = "sign";
  else if (ends(n, "_carpet") && n != "moss_carpet" && n != "pale_moss_carpet") k.weak = "carpet";
  else if (ends(n, "stained_glass") || ends(n, "stained_glass_pane")) k.weak = "glass";
  if (n == "chest" || n == "trapped_chest" || n == "barrel" || n == "ender_chest" || n == "hopper" || n == "dropper" || n == "dispenser") k.storage = n;
  else if (ends(n, "shulker_box")) k.storage = "shulker_box";
  return k;
}
int number(const std::string& props, const char* key) {
  size_t at = props.find(key);
  return at == std::string::npos ? -1 : std::atoi(props.c_str() + at + std::char_traits<char>::length(key));
}
std::string plain(std::string n) { std::replace(n.begin(), n.end(), '_', ' '); return n; }
} // namespace

Facts analyze(const ChunkBlocks& in, Dim dim, Limits lim, const std::function<bool(int, int, int)>& outside) {
  Facts f;
  f.chunk = in.chunk;
  if (in.sections.empty() || in.table.empty()) return f;
  const int bottom = in.sections.front().y * 16, height = int(in.sections.size()) * 16, bx = in.chunk.x * 16, bz = in.chunk.z * 16;
  std::vector<Kind> kinds;
  for (const auto& b : in.table) kinds.push_back(kindOf(b, dim));
  auto idx = [&](int x, int y, int z) -> int { // y counted from the bottom
    const auto& s = in.sections[size_t(y >> 4)];
    return s.blocks ? s.cells[size_t((y & 15) * 256 + z * 16 + x)] : -1;
  };
  // 1 = air, 0 = something firm, -1 = neither or unknown
  auto open = [&](int x, int y, int z) -> int {
    if (y < 0 || y >= height) return -1;
    if (x < 0 || x > 15 || z < 0 || z > 15) return outside ? (outside(bx + x, bottom + y, bz + z) ? 1 : 0) : -1;
    const int i = idx(x, y, z);
    if (i < 0) return -1;
    return kinds[size_t(i)].air ? 1 : kinds[size_t(i)].soft ? -1 : 0;
  };
  auto inside = [](int x, int z) { return x >= 0 && x < 16 && z >= 0 && z < 16; };
  auto world = [&](int x, int y, int z) { return Cell{bx + x, bottom + y, bz + z}; };

  // ---- one pass over every cell: what is there?
  std::vector<int> count(in.table.size(), 0);
  std::vector<Cell> first(in.table.size());
  std::vector<char> airSection(in.sections.size(), 1);
  bool anyAir = false;
  for (size_t si = 0; si < in.sections.size(); ++si) {
    const auto& s = in.sections[si];
    f.fresh += s.fresh > 0 ? 3 : s.fresh; // one untouched palette says more than one that could be either
    if (!s.blocks) { airSection[si] = 0; continue; }
    bool any = false, all = true;
    for (int c = 0; c < 4096; ++c) {
      const uint16_t i = s.cells[size_t(c)];
      if (i >= count.size()) return Facts{};
      if (!count[i]++) first[i] = world(c & 15, int(si) * 16 + (c >> 8), (c >> 4) & 15);
      if (kinds[i].air) any = true; else all = false;
      if (in.table[i].name == "kelp") { f.kelp++; if (number(in.table[i].props, "age=") >= 24) { f.kelpGrown++; f.growthAt = world(c & 15, int(si) * 16 + (c >> 8), (c >> 4) & 15); } }
    }
    airSection[si] = all ? 2 : any ? 1 : 0;
    anyAir |= any;
  }
  int tiles = 0, netherBricks = 0, blackBricks = 0, bestStrong = 0;
  for (size_t i = 0; i < kinds.size(); ++i) {
    if (!count[i]) continue;
    const std::string& n = in.table[i].name;
    const Kind& k = kinds[i];
    if (k.strong) {
      f.strong[n == "deepslate" ? "turned deepslate" : ends(n, "shulker_box") ? "shulker box" : ends(n, "concrete") ? "concrete" : plain(n)] += count[i];
      if (k.strong > bestStrong) { bestStrong = k.strong; f.baseAt = first[i]; }
    } else if (!k.weak.empty() && !bestStrong) f.baseAt = first[i];
    if (!k.weak.empty()) f.weak[k.weak] += count[i];
    if (!k.storage.empty()) { f.storage[plain(k.storage)] += count[i]; f.storageAt = first[i]; }
    if (n == "bell") f.village = true;
    if (n == "trial_spawner" || n == "vault" || n == "reinforced_deepslate" || n == "sculk_shrieker" || n == "end_portal_frame" || n == "dark_prismarine" || n == "gilded_blackstone" ||
        n == "tripwire" || n == "tuff_bricks" || n == "chiseled_tuff" || n == "heavy_core" || (dim == Dim::End && n == "purpur_block")) f.structure = true;
    if (n == "deepslate_tiles") tiles += count[i];
    if (n == "nether_bricks") netherBricks += count[i];
    if (n == "polished_blackstone_bricks") blackBricks += count[i];
    if ((n == "bee_nest" || n == "beehive") && number(in.table[i].props, "honey_level=") > 0) { f.honey += count[i]; if (!f.kelpGrown) f.growthAt = first[i]; }
  }
  if (tiles >= 20 || (dim == Dim::Nether && (netherBricks >= 30 || blackBricks >= 20))) f.structure = true;
  std::map<std::string, std::pair<int, int>> byName; // label -> weight, count
  for (size_t i = 0; i < kinds.size(); ++i) if (count[i] && kinds[i].strong) {
    auto& e = byName[ends(in.table[i].name, "concrete") ? "concrete" : ends(in.table[i].name, "shulker_box") ? "shulker" : in.table[i].name];
    e.first = std::max(e.first, kinds[i].strong); e.second += count[i];
  }
  for (auto& e : byName) {
    const int points = e.second.first * std::min(e.second.second, 4);
    f.strongScore += points;
    if (e.second.first >= 6) f.sureScore += points;
  }

  // ---- shapes nobody but a player digs
  if (anyAir) {
    static const int sx[4] = {1, -1, 0, 0}, sz[4] = {0, 0, 1, -1};
    // every wall inside this chunk first, the neighbours only for what is left
    auto walls = [&](int x, int y, int z, const int (*side)[2], int n, bool ask) {
      for (int i = 0; i < n; ++i) {
        const int nx = x + side[i][0], nz = z + side[i][1];
        if (inside(nx, nz) == ask) continue;
        if (open(nx, y, nz) != 0) return false;
      }
      return true;
    };
    static const int four[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z) {
      int from = -1;
      for (int y = 0; y <= height; ++y) {
        bool ok = false;
        if (y < height && airSection[size_t(y >> 4)] == 1) ok = open(x, y, z) == 1 && walls(x, y, z, four, 4, false);
        if (ok && from < 0) from = y;
        if (!ok && from >= 0) {
          int a = from; from = -1;
          if (y - a < lim.hole) continue;
          if (x == 0 || x == 15 || z == 0 || z == 15) { // the longest part that is closed on the outside too
            int best = 0, bestAt = a, run = 0;
            for (int q = a; q < y; ++q) { run = walls(x, q, z, four, 4, true) ? run + 1 : 0; if (run > best) { best = run; bestAt = q - run + 1; } }
            if (best >= lim.hole) f.holes.push_back({world(x, bestAt, z), world(x, bestAt + best - 1, z)});
          } else f.holes.push_back({world(x, a, z), world(x, y - 1, z)});
        }
      }
    }
    // 1 wide, 2 high, straight
    for (int axis = 0; axis < 2; ++axis) {
      const int dx = axis == 0, dz = axis == 1;
      const int side[2][2] = {{dz, dx}, {-dz, -dx}};
      for (int y = 1; y + 2 < height; ++y) {
        if (!airSection[size_t(y >> 4)] || !airSection[size_t((y + 1) >> 4)]) { continue; }
        for (int line = 0; line < 16; ++line) {
          int from = -1;
          for (int i = 0; i <= 16; ++i) {
            const int x = dx ? i : line, z = dz ? i : line;
            const bool ok = i < 16 && open(x, y, z) == 1 && open(x, y + 1, z) == 1 && open(x, y - 1, z) == 0 && open(x, y + 2, z) == 0 &&
                            walls(x, y, z, side, 2, false) && walls(x, y + 1, z, side, 2, false);
            if (ok && from < 0) from = i;
            if (ok || from < 0) continue;
            const int a = from; from = -1;
            if (i - a < lim.tunnel) continue;
            bool closed = true;
            if (line == 0 || line == 15) for (int q = a; q < i && closed; ++q) closed = walls(dx ? q : line, y, dz ? q : line, side, 2, true) && walls(dx ? q : line, y + 1, dz ? q : line, side, 2, true);
            if (closed) f.tunnels.push_back({world(dx ? a : line, y, dz ? a : line), world(dx ? i - 1 : line, y + 1, dz ? i - 1 : line)});
          }
        }
      }
    }
    // stairs: every step one further and one up, two or three high
    for (int d = 0; d < 4; ++d) {
      const int side[2][2] = {{sz[d], sx[d]}, {-sz[d], -sx[d]}};
      auto step = [&](int x, int y, int z) {
        if (!inside(x, z) || y < 1 || y + 3 >= height || !airSection[size_t(y >> 4)]) return false;
        if (open(x, y, z) != 1 || open(x, y + 1, z) != 1 || open(x, y - 1, z) != 0) return false;
        const int third = open(x, y + 2, z);
        if (third != 0 && !(third == 1 && open(x, y + 3, z) == 0)) return false;
        return walls(x, y, z, side, 2, false) && walls(x, y + 1, z, side, 2, false);
      };
      for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z) for (int y = 1; y + 3 < height; ++y) {
        if (airSection[size_t(y >> 4)] != 1) { y |= 15; continue; }
        if (!step(x, y, z) || step(x - sx[d], y - 1, z - sz[d])) continue;
        int n = 1;
        while (step(x + sx[d] * n, y + n, z + sz[d] * n)) ++n;
        if (n < lim.stairs) continue;
        bool closed = true;
        for (int i = 0; i < n && closed; ++i) closed = walls(x + sx[d] * i, y + i, z + sz[d] * i, side, 2, true);
        if (closed) f.stairs.push_back({world(x, y, z), world(x + sx[d] * (n - 1), y + n, z + sz[d] * (n - 1))});
      }
    }
    // a mined block or a torch taken away leaves plain air inside cave air
    int caveIds = 0;
    for (size_t i = 0; i < kinds.size(); ++i) if (kinds[i].cave && count[i]) caveIds++;
    if (caveIds) for (int y = 1; y + 1 < height; ++y) {
      if (!airSection[size_t(y >> 4)]) { y |= 15; continue; }
      for (int z = 1; z < 15; ++z) for (int x = 1; x < 15; ++x) {
        const int i = idx(x, y, z);
        if (i < 0 || !kinds[size_t(i)].air || kinds[size_t(i)].cave) continue;
        int cave = 0;
        for (int d = 0; d < 6; ++d) {
          const int n = d < 4 ? idx(x + sx[d], y, z + sz[d]) : idx(x, y + (d == 4 ? 1 : -1), z);
          cave += n >= 0 && kinds[size_t(n)].cave;
        }
        if (cave >= 5 && f.traces.size() < 64) f.traces.push_back(world(x, y, z));
      }
    }
  }

  // ---- portals: lit ones, and frames without the crying obsidian of a ruin
  int obsidian = -1, portal = -1; bool crying = false;
  for (size_t i = 0; i < in.table.size(); ++i) if (count[i]) {
    if (in.table[i].name == "obsidian") obsidian = int(i);
    if (in.table[i].name == "nether_portal") portal = int(i);
    crying |= in.table[i].name == "crying_obsidian";
  }
  if (portal >= 0) f.portals.push_back({first[size_t(portal)], first[size_t(portal)]});
  else if (obsidian >= 0 && !crying && count[size_t(obsidian)] >= 10) {
    auto is = [&](int x, int y, int z) { return inside(x, z) && y >= 0 && y < height && idx(x, y, z) == obsidian; };
    for (int y = 1; y + 3 < height && f.portals.empty(); ++y) for (int z = 0; z < 16 && f.portals.empty(); ++z) for (int x = 0; x < 16; ++x)
      for (int axis = 0; axis < 2; ++axis) {
        const int dx = axis == 0, dz = axis == 1;
        bool ok = true;
        for (int h = 0; h < 3 && ok; ++h) ok = is(x, y + h, z) && is(x + 3 * dx, y + h, z + 3 * dz) && !is(x + dx, y + h, z + dz) && !is(x + 2 * dx, y + h, z + 2 * dz);
        for (int w = 1; w < 3 && ok; ++w) ok = is(x + w * dx, y - 1, z + w * dz) && is(x + w * dx, y + 3, z + w * dz);
        if (ok && f.portals.empty()) f.portals.push_back({world(x, y - 1, z), world(x + 3 * dx, y + 3, z + 3 * dz)});
      }
  }

  // ---- a light that is brighter than everything around it, in a block that does not shine
  auto lightAt = [&](int x, int y, int z) -> int {
    if (y < 0 || y >= height) return -1;
    const auto& s = in.sections[size_t(y >> 4)];
    if (!s.lightValid) return -1;
    const int c = (y & 15) * 256 + z * 16 + x;
    return (s.light[size_t(c >> 1)] >> ((c & 1) * 4)) & 15;
  };
  for (size_t si = 0; si < in.sections.size(); ++si) {
    const auto& s = in.sections[si];
    if (!s.lightValid || !s.blocks || std::all_of(s.light.begin(), s.light.end(), [](uint8_t v) { return v == 0; })) continue;
    for (int c = 0; c < 4096; ++c) {
      const int x = c & 15, z = (c >> 4) & 15, y = int(si) * 16 + (c >> 8);
      if (x == 0 || x == 15 || z == 0 || z == 15) continue;
      const int l = lightAt(x, y, z);
      if (l < 6 || in.table[s.cells[size_t(c)]].light) continue;
      bool source = true;
      for (int d = 0; d < 6 && source; ++d) {
        const int n = d < 4 ? lightAt(x + (d == 0) - (d == 1), y, z + (d == 2) - (d == 3)) : lightAt(x, y + (d == 4 ? 1 : -1), z);
        source = n >= 0 && n <= l;
      }
      if (source && f.hiddenLight.size() < 32) f.hiddenLight.push_back(world(x, y, z));
    }
  }
  for (const auto& sp : in.spawners) if (sp.delay != 20) f.spawners.push_back({sp.x, sp.y, sp.z});
  return f;
}

float baseScore(const Facts& f, bool nearVillage, bool nearStructure) {
  if (f.structure || nearStructure) return float(f.sureScore);
  return f.strongScore + (nearVillage || f.village ? 0.f : 1.5f * f.weak.size());
}
int storageCount(const Facts& f) { int n = 0; for (auto& s : f.storage) n += s.second; return n; }
std::string summary(const std::map<std::string, int>& m, size_t most) {
  std::vector<std::pair<int, std::string>> v;
  for (auto& e : m) v.push_back({e.second, e.first});
  std::sort(v.rbegin(), v.rend());
  std::string o;
  for (size_t i = 0; i < v.size() && i < most; ++i) o += (o.empty() ? "" : ", ") + std::to_string(v[i].first) + " " + v[i].second;
  return o;
}

// ---------------------------------------------------------------- Base Chance
float baseChance(double minutes, int visits, int players, double fullMinutes, float evidence) {
  if (minutes <= 0) return 0.f;
  double c = 1.0 - std::exp(-2.3 * minutes / std::max(1.0, fullMinutes)); // 90 % at fullMinutes
  c += (1.0 - c) * 0.12 * std::min(std::max(visits - 1, 0), 4);           // they came back
  if (players > 3) c *= 3.0 / players;                                      // a spawn or a shop, not a base
  c += (1.0 - c) * 0.5 * std::clamp(evidence, 0.f, 1.f);                    // the blocks say so too
  return float(std::clamp(c, 0.0, 0.99));
}
void StayMap::see(const std::string& player, Chunk c, float y, double seconds, int64_t now) {
  if (player.empty() || !activity::validChunk(c) || !(seconds > 0) || seconds > 5) return;
  auto& cell = cells_[activity::key(c)];
  Stay& s = cell[player];
  if (!s.visits || now - s.last > 300) {
    // a step over the chunk border is not a new visit
    bool near = false;
    for (int x = -1; x <= 1 && !near; ++x) for (int z = -1; z <= 1 && !near; ++z) {
      auto it = cells_.find(activity::key({c.x + x, c.z + z}));
      if (it == cells_.end() || (!x && !z)) continue;
      auto p = it->second.find(player);
      if (p != it->second.end() && now - p->second.last <= 300) { near = true; s.visits = std::max(s.visits, p->second.visits); }
    }
    if (!near) s.visits++;
  }
  s.seconds += seconds; s.last = now; s.y = y;
}
std::vector<Spot> StayMap::spots(double full, double minMinutes, const std::function<float(Chunk)>& evidence) const {
  std::vector<Spot> all;
  for (const auto& cell : cells_) {
    const Chunk c = activity::unpack(cell.first);
    double own = 0; for (auto& p : cell.second) own += p.second.seconds;
    std::map<std::string, Stay> sum;
    bool peak = true; float ev = evidence ? evidence(c) : 0.f;
    for (int x = -1; x <= 1; ++x) for (int z = -1; z <= 1; ++z) {
      auto it = cells_.find(activity::key({c.x + x, c.z + z}));
      if (evidence) ev = std::max(ev, evidence({c.x + x, c.z + z}));
      if (it == cells_.end()) continue;
      double other = 0;
      for (auto& p : it->second) {
        other += p.second.seconds;
        Stay& s = sum[p.first];
        s.seconds += p.second.seconds; s.visits = std::max(s.visits, p.second.visits); s.last = std::max(s.last, p.second.last);
      }
      if (other > own || (other == own && it->first > cell.first)) peak = false;
    }
    if (!peak) continue;
    Spot s; s.chunk = c;
    for (auto& p : sum) {
      if (p.second.seconds >= 20) s.players++;
      if (p.second.seconds > s.seconds) { s.seconds = p.second.seconds; s.player = p.first; s.visits = p.second.visits; }
      s.last = std::max(s.last, p.second.last);
    }
    if (s.seconds < minMinutes * 60) continue;
    auto best = cell.second.end(); double most = -1;
    for (auto p = cell.second.begin(); p != cell.second.end(); ++p) if (p->second.seconds > most) { most = p->second.seconds; best = p; }
    s.y = best->second.y;
    s.chance = baseChance(s.seconds / 60, s.visits, s.players, full, ev);
    all.push_back(s);
  }
  std::sort(all.begin(), all.end(), [](const Spot& a, const Spot& b) { return a.chance != b.chance ? a.chance > b.chance : a.seconds > b.seconds; });
  return all;
}
std::string StayMap::save() const {
  nlohmann::json j = nlohmann::json::array();
  for (const auto& cell : cells_) for (const auto& p : cell.second) {
    if (p.second.seconds < 10) continue; // only passing by
    const Chunk c = activity::unpack(cell.first);
    j.push_back({c.x, c.z, p.first, std::round(p.second.seconds), p.second.visits, p.second.last, std::round(p.second.y)});
  }
  return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}
bool StayMap::load(const std::string& text) {
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_array()) return false;
  cells_.clear();
  for (const auto& e : j) {
    if (!e.is_array() || e.size() != 7 || !e[0].is_number_integer() || !e[1].is_number_integer() || !e[2].is_string()) continue;
    bool numbers = true; for (size_t i = 3; i < 7; ++i) numbers &= e[i].is_number();
    const Chunk c{e[0].get<int>(), e[1].get<int>()};
    if (!numbers || !activity::validChunk(c)) continue;
    cells_[activity::key(c)][e[2].get<std::string>()] = {e[3].get<double>(), e[4].get<int>(), e[5].get<int64_t>(), e[6].get<float>()};
  }
  return true;
}
} // namespace grinch::finder
