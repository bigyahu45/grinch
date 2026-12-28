// A whole loaded chunk as the finder modules see it. Read-only copy, no game types.
#pragma once
#include "core/activity_data.h"

namespace grinch::finder {
struct BlockInfo {
  std::string name;       // "chest", "air", "cave_air"
  std::string props;      // "age=24"; only for the blocks whose state says something
  uint8_t light = 0;      // light the block gives off
};
struct SectionBlocks {
  int y = 0;
  bool blocks = false, lightValid = false;
  int fresh = 0;          // palette order: 1 = generated just now, -1 = came from disk, 0 = cannot tell
  std::array<uint16_t, 4096> cells{};  // index into ChunkBlocks::table, y * 256 + z * 16 + x
  std::array<uint8_t, 2048> light{};   // block light, two cells per byte
};
struct Spawner { int x = 0, y = 0, z = 0, delay = 20; };
struct ChunkBlocks {
  activity::Chunk chunk;
  std::vector<BlockInfo> table;
  std::vector<SectionBlocks> sections; // bottom to top, without gaps
  std::vector<Spawner> spawners;
};
} // namespace grinch::finder
