// GRINCH core utilities: strings, filesystem, rng, time, debug logging.
#pragma once
#include <atomic>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef near
#undef far
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <sys/stat.h>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <system_error>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <algorithm>
#include <random>
#include <chrono>
#include <sstream>
#include <fstream>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <cctype>

namespace grinch {

namespace fs = std::filesystem;

inline std::string lower(std::string_view s) {
  std::string r(s); std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  return r;
}
inline bool contains(std::string_view hay, std::string_view needle) {
  return hay.find(needle) != std::string_view::npos;
}
inline bool startsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
inline std::vector<std::string> split(std::string_view s, char delim) {
  std::vector<std::string> out; std::string cur;
  for (char c : s) { if (c == delim) { out.push_back(cur); cur.clear(); } else cur += c; }
  if (!cur.empty()) out.push_back(cur);
  return out;
}
inline std::string trim(std::string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) a++;
  while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
  return std::string(s.substr(a, b - a));
}
inline uint64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline uint64_t nowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Fast xorshift rng, seedable per usage site for stable-but-random module behavior.
struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
  uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
  double next01() { return (double)(next() >> 11) * (1.0 / 9007199254740992.0); }
  double range(double a, double b) { return a + (b - a) * next01(); }
  int irange(int a, int b) { return a + (int)(next01() * (b - a + 1)); }
};

// Gaussian noise (Box-Muller) for legit CPS jitter / aim smoothing noise.
inline double gauss(Rng& r, double mean, double sd) {
  double u1 = std::max(1e-9, r.next01()), u2 = r.next01();
  return mean + sd * std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
}

// Shared app data for settings, profiles and friends:
// $XDG_DATA_HOME/Grinch, else ~/.local/share/Grinch. Windows: %LOCALAPPDATA%\\Grinch.
inline fs::path dataDir() {
  static const fs::path target = [] {
    fs::path root;
#ifdef _WIN32
    const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
    root = local && *local ? fs::path(local) : fs::temp_directory_path();
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    if (xdg && *xdg) root = xdg;
    else if (home && *home) root = fs::path(home) / ".local" / "share";
    else root = fs::temp_directory_path();
#endif
    fs::path dir = root / "Grinch";
    std::error_code error;
    fs::create_directories(dir, error);
    return dir;
  }();
  return target;
}

// Log: always written (first 400 lines per session, unlimited with GRINCH_DEBUG=1).
// Writes to $XDG_DATA_HOME/Grinch/debug.log (default ~/.local/share/Grinch/debug.log).
inline bool grinchDebugOn() {
  const char* v = std::getenv("GRINCH_DEBUG");
  return v && *v;
}
inline FILE* openFile(const fs::path& p, const char* mode) {
#ifdef _WIN32
  return _wfopen(p.c_str(), std::wstring(mode, mode + std::strlen(mode)).c_str());
#else
  return std::fopen(p.c_str(), mode);
#endif
}
inline void dlogf(const char* fmt, ...) {
  static std::atomic<int> lines{0};
  static std::atomic<bool> fresh{true};
  const int n = lines.fetch_add(1);
  if (n >= 400 && !grinchDebugOn()) return;
  char buf[2048];
  va_list ap; va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  const bool truncate = fresh.exchange(false);
  if (FILE* f = openFile(dataDir() / "debug.log", truncate ? "w" : "a")) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    tm lt{};
#ifdef _WIN32
    const time_t sec = ts.tv_sec;
    localtime_s(&lt, &sec);
#else
    localtime_r(&ts.tv_sec, &lt);
#endif
    std::fprintf(f, "[%02d:%02d:%02d.%03d] %s\n", lt.tm_hour, lt.tm_min, lt.tm_sec,
                 (int)(ts.tv_nsec / 1000000), buf);
    std::fclose(f);
  }
}

// Short notification sound (replaces the former Win32 MessageBeep). Plays the freedesktop
// "message" sound through PipeWire/PulseAudio when available, else rings the terminal bell.
// Rate limited and fully asynchronous: it never blocks the render thread.
#ifndef _WIN32
extern "C" char** environ;
#endif
inline void systemBeep() {
  static std::atomic<uint64_t> last{0};
  const uint64_t now = nowMs();
  if (now - last.load() < 800) return;
  last.store(now);
#ifdef _WIN32
  MessageBeep(MB_OK);
#else
  std::thread([] {
    const char* sound = "/usr/share/sounds/freedesktop/stereo/message.oga";
    std::error_code ec;
    if (fs::exists(sound, ec)) {
      for (const char* player : {"pw-play", "paplay"}) {
        const char* argv[] = {player, sound, nullptr};
        pid_t pid = 0;
        if (posix_spawnp(&pid, player, nullptr, nullptr, const_cast<char* const*>(argv), environ) == 0) {
          int status = 0;
          waitpid(pid, &status, 0);
          return;
        }
      }
    }
    std::fputc('\a', stderr);
    std::fflush(stderr);
  }).detach();
#endif
}

inline std::string readFile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  std::ostringstream ss; ss << f.rdbuf();
  return ss.str();
}
inline bool writeFile(const fs::path& p, std::string_view data) {
  // Written next to the target and renamed over it: a crash or a full disk never leaves half a file.
  std::error_code ec; fs::create_directories(p.parent_path(), ec);
  const fs::path target = fs::is_symlink(p, ec) ? fs::weakly_canonical(p, ec) : p;
  fs::path tmp = target;
  tmp += ".tmp";
  FILE* f = openFile(tmp, "wb");
  if (!f) return false;
  bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  ok = fflush(f) == 0 && ok;
  ok = fclose(f) == 0 && ok;
  if (ok) { fs::rename(tmp, target, ec); ok = !ec; }
  if (!ok) fs::remove(tmp, ec);
  return ok;
}

} // namespace grinch
