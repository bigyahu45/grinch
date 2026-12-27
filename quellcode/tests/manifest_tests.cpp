// What Grinch.exe reads from jars/latest.properties before it updates itself.
#include "windows/manifest.h"
#include <cstdio>

int main() {
  int bad = 0;
  auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); bad++; } };
  const std::string m = "version=0.23\r\nminecraft=1.21.11\nexe.sha256=" + std::string(64, 'a') + "\n";
  check(manifest::value(m, "version") == "0.23", "value");
  check(manifest::value(m, "exe.sha256").size() == 64, "last value");
  check(manifest::value(m, "sha256").empty() && manifest::value("", "version").empty(), "only whole keys");
  check(manifest::newer("0.24", "0.23") && manifest::newer("0.100", "0.99") && manifest::newer("1", "0.23") && manifest::newer("0.23.1", "0.23"), "newer");
  check(!manifest::newer("0.23", "0.23") && !manifest::newer("0.22", "0.23") && !manifest::newer("0.23.0", "0.23"), "not newer");
  check(!manifest::newer("9.x", "0.23") && !manifest::newer("", "0.23") && !manifest::newer("1..2", "0.23") && !manifest::newer("1234567", "0.23"), "nonsense is not newer");
  check(manifest::isSha256(std::string(64, 'f')) && !manifest::isSha256(std::string(64, 'G')) && !manifest::isSha256("ab"), "sha256");
  check(manifest::isJar("grinch-0.24-release.jar"), "JAR name");
  check(!manifest::isJar("grinch-../../x.jar") && !manifest::isJar("grinch-a\\b.jar") && !manifest::isJar("grinch-x.exe") && !manifest::isJar("grinch-.jar") && !manifest::isJar(""), "not a JAR name");
  if (!bad) std::puts("manifest ok");
  return bad;
}
