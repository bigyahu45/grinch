// Saving is atomic, and a damaged profile is kept instead of being replaced by the defaults.
#include "core/client.h"
#include "core/util.h"
#include <cstdio>

using namespace grinch;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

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
  std::printf("%s\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
