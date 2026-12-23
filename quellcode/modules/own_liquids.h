// Water and lava we placed ourselves. The bucket hook (GrinchBucketHook) reports the exact block
// each time our own bucket is emptied, by hand or by a module; entries go away as soon as the
// block is no longer a source of that liquid.
#pragma once
#include "core/game.h"
#include <vector>

namespace grinch::bh::liquids {

enum Kind { None = 0, Water, Lava };

Kind sourceAt(Game& g, int x, int y, int z); // None for air, blocks and flowing liquid

void placed(int x, int y, int z);            // render thread, right after the block was set
void update(Game& g, const GameSnapshot& s); // every frame; checks the entries at most every 50 ms
void clear();

// ms since we placed the liquid there, -1 = not ours. A water source that formed on its own
// between two of ours counts as ours.
int64_t ownAge(Game& g, int x, int y, int z);

} // namespace grinch::bh::liquids
