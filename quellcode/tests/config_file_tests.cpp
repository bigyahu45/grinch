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
  // switching profiles: a hotkey the new one does not have goes away, nonsense values are left out
  Module* totem = client().mm().byId("auto-totem");
  if (!totem) { register_builtin_modules(client().mm()); totem = client().mm().byId("auto-totem"); }
  CHECK(totem);
  totem->bindKey = 0;
  client().saveConfig("nokey");
  totem->bindKey = 71;
  client().loadConfig("nokey");
  CHECK(totem->bindKey == 0);
  Setting* delay = totem->find("auto-totem-delay");
  delay->f = 1e9f;
  client().saveConfig("nokey");
  client().loadConfig("nokey");
  CHECK(delay->f == delay->max);

  // walking towards a yaw: looking south (0), west (90) is to the right
  Keys k; GameSnapshot snap; snap.self.yaw = 0;
  bh::driveKeys(k, snap, 90);
  CHECK(k.down[68] && !k.down[65] && !k.down[87] && !k.down[83]);
  bh::driveKeys(k, snap, -90);
  CHECK(k.down[65] && !k.down[68]);
  bh::driveKeys(k, snap, 0);
  CHECK(k.down[87] && !k.down[65] && !k.down[68]);
  client().handleKey(65, true); // letting go gives the player his own key back
  bh::releaseDriveKeys(k);
  CHECK(k.down[65] && !k.down[87]);
  client().handleKey(65, false);

  client().aliases = { { "Bob", "Player1" } };
  CHECK(client().masked("Bob: hi") == "Player1: hi");
  client().aliases.clear();
  CHECK(client().masked("Bob: hi") == "Bob: hi");

  // ---- profiles: any name that is typed can be read again
  client().init(&k);
  Client& c = client();
  Module* aim = c.mm().byId("aim-assist");
  Setting* speed = aim->find("aim-assist-speed");
  CHECK(Client::configName(" a/b ") == "ab" && Client::configName("../..").empty() && Client::configName("M\u00fcller") == "M\u00fcller");
  CHECK(Client::configName(std::string(59, 'x') + "\u00fc" "abc") == std::string(59, 'x'));
  for (std::string typed : { "a/b", "M\u00fcller", "x.y..z", std::string(300, 'n').c_str() }) {
    speed->f = 33.f;
    CHECK(c.saveConfig(typed));
    speed->f = 1.f;
    CHECK(c.switchConfig(Client::configName(typed)) && speed->f == 33.f && c.currentConfig == Client::configName(typed));
  }
  const auto all = c.listConfigs();
  CHECK(std::count(all.begin(), all.end(), "ab") == 1 && std::count(all.begin(), all.end(), "M\u00fcller") == 1);

  // a toggle key belongs to its profile, and changes just before the switch are not lost
  aim->bindKey = 0;
  c.saveConfig("plain");
  CHECK(c.switchConfig("ab"));
  aim->bindKey = 71; speed->f = 44.f;
  c.scheduleSave();
  CHECK(c.switchConfig("plain") && aim->bindKey == 0);
  CHECK(c.switchConfig("ab") && aim->bindKey == 71 && speed->f == 44.f);

  // a damaged profile changes nothing
  writeFile(dir / "bad.cfg", "rubbish");
  aim->setEnabled(true);
  CHECK(!c.switchConfig("bad") && aim->enabled.load() && c.currentConfig == "ab" && aim->bindKey == 71);
  aim->setEnabled(false);

  // values no menu could have set
  speed->f = 1e9f; aim->find("aim-assist-target-type")->i = 99; c.menuKey = 0;
  c.saveConfig("wild");
  c.menuKey = 344;
  CHECK(c.switchConfig("wild") && speed->f == speed->max && aim->enumVal("aim-assist-target-type") == "All" && c.menuKey == 344);
  CHECK(c.mm().byId("item-esp")->find("item-esp-scale")->decimals == 1 && speed->decimals == 0);

  // a letter as menu key can still be typed into the menu's text fields
  c.menuKey = 77; c.menuOpen = true; c.menuTyping = true;
  c.handleKey(77, true, false); c.handleKey(77, false, false);
  CHECK(c.menuOpen.load());
  c.menuTyping = false;
  c.handleKey(77, true, false); c.handleKey(77, false, false);
  CHECK(!c.menuOpen.load());

  Macros names;
  names.add(); names.add();
  names.remove(names.list[0].id);
  CHECK(names.add().name == "Macro 3");

  std::printf("%s\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
