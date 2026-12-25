// Saving is atomic, and a damaged profile is kept instead of being replaced by the defaults.
#include "core/client.h"
#include "core/util.h"
#include "modules/helpers.h"
#include <cstdio>
#include <map>

using namespace grinch;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

struct Keys final : Game {
  std::map<int, bool> down;
  void setKey(int k, bool on) override { down[k] = on; }
  void attack(uint64_t) override {} void leftClick() override {} void swapAttack(uint64_t, int, bool) override {}
  void useItem() override {} void useItemOn(Vec3, Vec3, int) override {} void setRotation(float, float, bool) override {}
  void jump() override {} void setSprint(bool) override {} void dropHeld(bool) override {}
  void clickSlot(int, int, const char*) override {} void setHotbar(int) override {} void closeScreen() override {}
  void setTimer(float) override {} void sendChat(const std::string&) override {}
  bool blockAt(const Vec3&) override { return false; } void holdFakeLag(bool) override {}
  void executeOnGameThread(std::function<void()> fn) override { fn(); }
};

int main() {
  const fs::path dir = dataDir() / "configs", file = dir / "default.cfg";
  fs::remove_all(dir);

  CHECK(writeFile(file, "one") && readFile(file) == "one");
  CHECK(writeFile(file, "two") && readFile(file) == "two");
  CHECK(!fs::exists(file.string() + ".tmp"));

  // a target that cannot be replaced reports the failure and leaves nothing behind
  fs::create_directories(dir / "taken" / "x");
  CHECK(!writeFile(dir / "taken", "data"));
  CHECK(!fs::exists((dir / "taken").string() + ".tmp"));

  // a symlinked profile stays a symlink
  writeFile(dir / "real.cfg", "old");
  fs::create_symlink(dir / "real.cfg", dir / "link.cfg");
  CHECK(writeFile(dir / "link.cfg", "new"));
  CHECK(fs::is_symlink(dir / "link.cfg") && readFile(dir / "real.cfg") == "new");

  CHECK(!client().loadConfig("default")); // "two" is no profile
  CHECK(readFile(file.string() + ".broken") == "two");

  client().menuKey = 265;
  client().saveConfig("default");
  client().menuKey = 344;
  client().loadConfig("default");
  CHECK(client().menuKey == 265);
  // walking towards a yaw: looking south (0), west (90) is to the right
  Keys k; GameSnapshot snap; snap.self.yaw = 0;
  bh::driveKeys(k, snap, 90);
  CHECK(k.down[68] && !k.down[65] && !k.down[87] && !k.down[83]);
  bh::driveKeys(k, snap, -90);
  CHECK(k.down[65] && !k.down[68]);
  bh::driveKeys(k, snap, 0);
  CHECK(k.down[87] && !k.down[65] && !k.down[68]);

  client().aliases = { { "Bob", "Player1" } };
  CHECK(client().masked("Bob: hi") == "Player1: hi");
  client().aliases.clear();
  CHECK(client().masked("Bob: hi") == "Bob: hi");

  std::printf("%s\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
