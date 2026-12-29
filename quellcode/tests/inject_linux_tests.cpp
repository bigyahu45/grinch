// Tests the pure parts of the Linux injector: the SHA-256 that checks a download, the exact bytes the
// HotSpot attach socket expects, and how the VM's answer is read. The socket/curl/process code in
// linux/inject_linux.cpp needs a live JVM and is exercised by hand; these run everywhere.
#include "linux/attach.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace grinch_attach;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

int main() {
  // ---- SHA-256 against the standard vectors
  CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256_hex("The quick brown fox jumps over the lazy dog") ==
        "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
  // a block-boundary case (56 and 64 bytes exercise the padding)
  CHECK(sha256_hex(std::string(56, 'a')).size() == 64);
  CHECK(sha256_hex(std::string(1000, 'x')) ==
        "44f8354494a5ba03ba1792a8d3e9c534c47a9181980fde7a3f44b06ef2ae7c7f");

  // ---- the attach request HotSpot expects: "1\0load\0instrument\0false\0<jar>=<status>\0"
  std::string req = attach_request("load", { "instrument", "false", "/x/grinch.jar=/tmp/r.txt" });
  const char expect[] = "1\0load\0instrument\0false\0/x/grinch.jar=/tmp/r.txt\0";
  CHECK(req == std::string(expect, sizeof expect - 1));
  CHECK(req.size() == sizeof expect - 1);

  // missing arguments are sent empty, but the three NUL separators stay
  std::string two = attach_request("load", { "instrument", "false" });
  const char expect2[] = "1\0load\0instrument\0false\0\0";
  CHECK(two == std::string(expect2, sizeof expect2 - 1));

  // ---- reading the VM's answer: a status number on the first line, then its output
  std::string rest;
  CHECK(attach_completion("0\n", &rest) == 0);
  CHECK(rest.empty());
  CHECK(attach_completion("0\nalles eingebunden\n", &rest) == 0);
  CHECK(rest == "alles eingebunden\n");
  CHECK(attach_completion("101\nAgentLoadException\n", &rest) == 101);
  CHECK(rest == "AgentLoadException\n");
  CHECK(attach_completion("return code: 0") == -1); // not a number -> unreadable

  if (failures == 0) std::printf("inject_linux: all tests passed\n");
  return failures ? 1 : 0;
}
