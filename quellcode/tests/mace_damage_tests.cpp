// Auto Mace, "Best Mace": which enchantment wins depends on the height and the target's armor.
#include "modules/heart_math.h"
#include <cstdio>

using namespace grinch::bh;

int main() {
  int bad = 0;
  auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); bad++; } };
  auto density = [](float fall, float armor, float tough) { return hearts::maceDamage(fall, 5, 0, armor, tough); };
  auto breach = [](float fall, float armor, float tough) { return hearts::maceDamage(fall, 0, 4, armor, tough); };
  check(breach(3.f, 20.f, 12.f) > density(3.f, 20.f, 12.f), "Breach wins on a short fall against netherite");
  check(density(40.f, 20.f, 12.f) > breach(40.f, 20.f, 12.f), "Density wins on a long fall");
  check(density(3.f, 0.f, 0.f) > breach(3.f, 0.f, 0.f), "Density wins without armor");
  check(hearts::maceDamage(1.f, 5, 0, 0.f, 0.f) == hearts::weaponDamage("mace"), "no smash below 1.5 blocks");
  check(hearts::spearDamage("diamond_spear", 0.f) == 1.f, "standing still adds nothing");
  check(hearts::spearDamage("diamond_spear", -1.f) == 1.f, "moving away adds nothing");
  check(hearts::spearDamage("diamond_spear", 0.28f) == 7.f, "sprinting (5.6 blocks/s) deals 7 on diamond, as measured");
  check(hearts::spearDamage("netherite_spear", 1.f) == 25.f, "20 blocks/s on netherite");
  if (!bad) std::puts("mace damage ok");
  return bad;
}
