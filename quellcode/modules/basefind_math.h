// What a chunk tells about players: pure logic without game or renderer.
#pragma once
#include "core/chunk_blocks.h"
#include <functional>
#include <map>
#include <unordered_map>

namespace grinch::finder {
using activity::Chunk;
struct Cell { int x = 0, y = 0, z = 0; };
struct Span { Cell a, b; };       // both ends included
enum class Dim { Overworld, Nether, End };

struct Facts {
  Chunk chunk;
  uint64_t at = 0;
  std::map<std::string, int> strong;  // blocks the world does not make: name -> count
  std::map<std::string, int> weak;    // also found in villages and mineshafts
  std::map<std::string, int> storage;
  Cell baseAt, storageAt;             // one of them, for the marker
  int strongScore = 0, sureScore = 0; // sure = also counts inside a structure
  bool structure = false, village = false;
  int fresh = 0;                      // > 0 new chunk, < 0 old chunk
  std::vector<Span> holes, tunnels, stairs;
  std::vector<Cell> traces;           // plain air in the middle of cave air
  std::vector<Span> portals;
  std::vector<Cell> spawners;         // spawners somebody was near
  std::vector<Cell> hiddenLight;      // light without a lamp
  int kelp = 0, kelpGrown = 0, honey = 0;
  Cell growthAt;
};
struct Limits { int hole = 12, tunnel = 8, stairs = 6; };
// air(x, y, z): is a cell of a neighbour chunk air? Only asked for what looks right so far.
Facts analyze(const ChunkBlocks&, Dim, Limits, const std::function<bool(int, int, int)>& air);
// How much looks built by players. nearVillage: a bell within a few chunks.
// nearStructure: trial chambers, an ancient city ... in a chunk around it
float baseScore(const Facts&, bool nearVillage, bool nearStructure = false);
int storageCount(const Facts&);
std::string summary(const std::map<std::string, int>&, size_t most);

// ---- Base Chance: where do other players spend their time?
struct Stay { double seconds = 0; int visits = 0; int64_t last = 0; float y = 64; };
struct Spot { Chunk chunk; float chance = 0; std::string player; double seconds = 0; int visits = 0, players = 0; float y = 64; int64_t last = 0; };
class StayMap {
public:
  void see(const std::string& player, Chunk c, float y, double seconds, int64_t now); // now: seconds since 1970
  // evidence: 0..1, how sure the other finders are about this chunk
  std::vector<Spot> spots(double fullMinutes, double minMinutes, const std::function<float(Chunk)>& evidence) const;
  void clear() { cells_.clear(); }
  bool empty() const { return cells_.empty(); }
  size_t size() const { return cells_.size(); }
  std::string save() const;
  bool load(const std::string&);
private:
  std::unordered_map<uint64_t, std::map<std::string, Stay>> cells_;
};
// minutes: longest stay of one player; visits: how often they came back; players: how many were there
float baseChance(double minutes, int visits, int players, double fullMinutes, float evidence);
} // namespace grinch::finder
