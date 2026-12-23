#include "modules/own_liquids.h"
#include <algorithm>
#include <cmath>

namespace grinch::bh::liquids {

namespace {

struct Cell { int x, y, z; Kind kind; uint64_t at; };
constexpr size_t kMaxCells = 512;
constexpr float kCheckRange = 48.f; // further away the chunk may be unloaded: keep what we know

std::vector<Cell> cells;
uint64_t world = 0, nextCheck = 0;

const Cell* find(int x, int y, int z) {
  for (auto& c : cells) if (c.x == x && c.y == y && c.z == z) return &c;
  return nullptr;
}

} // namespace

Kind sourceAt(Game& g, int x, int y, int z) {
  Vec3 p((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f);
  std::string n = lower(g.blockNameAt(p));
  Kind k = isId(n, "water") ? Water : isId(n, "lava") ? Lava : None;
  return k != None && g.liquidSourceAt(p) != 0 ? k : None;
}

void placed(int x, int y, int z) {
  cells.erase(std::remove_if(cells.begin(), cells.end(), [&](const Cell& c) { return c.x == x && c.y == y && c.z == z; }), cells.end());
  if (cells.size() >= kMaxCells) cells.erase(cells.begin());
  cells.push_back({ x, y, z, None, nowMs() });
  dlogf("liquids: own bucket emptied at %d %d %d", x, y, z);
}

void clear() { cells.clear(); }

void update(Game& g, const GameSnapshot& s) {
  if (!s.inGame) { clear(); return; }
  if (cells.empty() || nowMs() < nextCheck) return;
  nextCheck = nowMs() + 50;
  if (uint64_t w = g.activityWorld(); w != world) { // another server or dimension
    if (world) cells.erase(std::remove_if(cells.begin(), cells.end(), [](const Cell& c) { return c.kind != None; }), cells.end());
    world = w;
  }
  cells.erase(std::remove_if(cells.begin(), cells.end(), [&](Cell& c) {
    if (s.self.pos.distTo(Vec3((float)c.x, (float)c.y, (float)c.z)) > kCheckRange) return false;
    Kind now = sourceAt(g, c.x, c.y, c.z);
    if (c.kind == None) c.kind = now;
    return now == None || now != c.kind;
  }), cells.end());
}

int64_t ownAge(Game& g, int x, int y, int z) {
  const uint64_t now = nowMs();
  if (const Cell* c = find(x, y, z)) return (int64_t)(now - c->at);
  if (cells.size() < 2 || sourceAt(g, x, y, z) != Water) return -1;
  int n = 0;
  uint64_t newest = 0;
  static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
  for (auto& o : d)
    if (const Cell* c = find(x + o[0], y, z + o[1]); c && c->kind != Lava) { n++; newest = std::max(newest, c->at); }
  return n >= 2 ? (int64_t)(now - newest) : -1;
}

} // namespace grinch::bh::liquids
