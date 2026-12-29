// grinch-inject-linux: starts Grinch in a Minecraft 1.21.11 (Fabric) that is already running, on Linux.
//
// Wine cannot do what Grinch.exe does on Windows (write a thread into the process), and it does not need to:
// Grinch is loaded over HotSpot's own attach interface, which on Linux is a Unix socket (/tmp/.java_pid<pid>)
// plus a SIGQUIT -- the same mechanism as `jcmd`. Nothing is hidden: the JVM loads a normal JAR as a
// java.lang.instrument agent, and a VM started with -XX:+DisableAttachMechanism refuses.
//
// The tool reads a process's command line only to tell whether it is a Minecraft; it never stores or prints it,
// so a launcher's access token in that command line is not touched.
#include "linux/attach.h"
#include "windows/manifest.h" // header-only, no Windows in it

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

using grinch_attach::attach_request;
using grinch_attach::attach_completion;
using grinch_attach::sha256_hex;

#ifndef GRINCH_VERSION
#define GRINCH_VERSION "0"
#endif
#ifndef GRINCH_UPDATE_BASE
#define GRINCH_UPDATE_BASE "https://raw.githubusercontent.com/bigyahu45/grinch/main/"
#endif

namespace {

constexpr size_t kMaxJar = 64u << 20;
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

bool exists(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0; }

std::string read_file(const std::string& path, size_t limit = kMaxJar) {
  int fd = ::open(path.c_str(), O_RDONLY);
  if (fd < 0) return {};
  std::string out;
  char buf[64 * 1024];
  for (ssize_t n; (n = ::read(fd, buf, sizeof buf)) > 0;) {
    out.append(buf, n);
    if (out.size() > limit) { out.clear(); break; }
  }
  ::close(fd);
  return out;
}

bool write_file(const std::string& path, const std::string& data) {
  int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  size_t off = 0;
  bool ok = true;
  while (off < data.size()) {
    ssize_t n = ::write(fd, data.data() + off, data.size() - off);
    if (n <= 0) { ok = false; break; }
    off += n;
  }
  ::close(fd);
  if (!ok) ::unlink(path.c_str());
  return ok;
}

std::string cache_dir() {
  const char* xdg = ::getenv("XDG_CACHE_HOME");
  const char* home = ::getenv("HOME");
  std::string dir = xdg && *xdg ? std::string(xdg) : (home ? std::string(home) + "/.cache" : "/tmp");
  ::mkdir(dir.c_str(), 0755);
  dir += "/grinch";
  ::mkdir(dir.c_str(), 0755);
  return dir;
}

// ---- download (shells out to curl with an argument vector, so no path goes through a shell)
std::string curl_get(const std::string& url, size_t limit) {
  int pipefd[2];
  if (::pipe(pipefd) != 0) fail("Kein Pipe fuer den Download");
  pid_t pid = ::fork();
  if (pid < 0) { ::close(pipefd[0]); ::close(pipefd[1]); fail("curl laesst sich nicht starten"); }
  if (pid == 0) {
    ::dup2(pipefd[1], STDOUT_FILENO);
    ::close(pipefd[0]);
    ::close(pipefd[1]);
    int devnull = ::open("/dev/null", O_WRONLY);
    if (devnull >= 0) { ::dup2(devnull, STDERR_FILENO); ::close(devnull); }
    const char* argv[] = { "curl", "-fsSL", "--max-time", "25", "--retry", "2",
                           "-A", "grinch-inject", "--", url.c_str(), nullptr };
    ::execvp("curl", const_cast<char* const*>(argv));
    ::_exit(127);
  }
  ::close(pipefd[1]);
  std::string out;
  char buf[64 * 1024];
  for (ssize_t n; (n = ::read(pipefd[0], buf, sizeof buf)) > 0;) {
    out.append(buf, n);
    if (out.size() > limit) { out.clear(); break; }
  }
  ::close(pipefd[0]);
  int status = 0;
  ::waitpid(pid, &status, 0);
  if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0)) fail("Keine Verbindung zu GitHub");
  return out;
}

// newest cached grinch-<version>-release.jar, for when GitHub cannot be reached
std::string newest_cached(const std::string& dir) {
  DIR* d = ::opendir(dir.c_str());
  if (!d) return {};
  std::string best, bestVersion;
  for (dirent* e; (e = ::readdir(d));) {
    std::string name = e->d_name;
    const std::string pre = "grinch-", suf = "-release.jar";
    if (name.size() <= pre.size() + suf.size() || name.rfind(pre, 0) != 0 ||
        name.compare(name.size() - suf.size(), suf.size(), suf) != 0)
      continue;
    std::string v = name.substr(pre.size(), name.size() - pre.size() - suf.size());
    if (!manifest::isVersion(v)) continue;
    if (bestVersion.empty() || manifest::newer(v, bestVersion)) { bestVersion = v; best = dir + "/" + name; }
  }
  ::closedir(d);
  return best;
}

// returns a path to the newest release JAR, downloading and checking it when GitHub can be reached
std::string latest_jar() {
  const std::string dir = cache_dir();
  std::string props;
  try { props = curl_get(std::string(GRINCH_UPDATE_BASE) + "jars/latest.properties", 64 * 1024); }
  catch (const std::exception&) { props.clear(); }

  if (!props.empty()) {
    const std::string name = manifest::value(props, "release.file");
    const std::string hash = manifest::value(props, "release.sha256");
    if (manifest::isJar(name) && manifest::isSha256(hash)) {
      const std::string target = dir + "/" + name;
      if (exists(target) && sha256_hex(read_file(target)) == hash) return target; // already current
      const std::string jar = curl_get(std::string(GRINCH_UPDATE_BASE) + "jars/" + name, kMaxJar);
      if (jar.rfind("PK", 0) != 0 || sha256_hex(jar) != hash) fail("Der Download der Mod ist beschaedigt");
      const std::string part = target + ".part";
      if (!write_file(part, jar) || ::rename(part.c_str(), target.c_str()) != 0)
        fail("Die Mod laesst sich nicht nach " + dir + " speichern");
      return target;
    }
  }
  const std::string cached = newest_cached(dir);
  if (!cached.empty()) {
    std::fprintf(stderr, "Keine Verbindung zu GitHub -- nehme die zwischengespeicherte Version.\n");
    return cached;
  }
  fail("Keine Verbindung zu GitHub und keine gespeicherte Mod im Cache");
  return {};
}

// ---- find a running Minecraft
std::string proc_comm(int pid) {
  std::string c = read_file("/proc/" + std::to_string(pid) + "/comm", 256);
  while (!c.empty() && (c.back() == '\n' || c.back() == '\r')) c.pop_back();
  return c;
}
// Reads the command line ONLY to answer yes/no, and lets the buffer go out of scope at once.
// A launcher's access token lives here, so nothing from it is kept, returned or printed.
bool looks_like_minecraft(int pid) {
  std::string cmd = read_file("/proc/" + std::to_string(pid) + "/cmdline", 256 * 1024);
  bool yes = cmd.find("net.fabricmc") != std::string::npos ||
             cmd.find("minecraft") != std::string::npos ||
             cmd.find("Minecraft") != std::string::npos;
  std::memset(cmd.data(), 0, cmd.size());
  return yes;
}
std::vector<int> java_pids() {
  std::vector<int> pids;
  DIR* d = ::opendir("/proc");
  if (!d) return pids;
  const pid_t self = ::getpid();
  for (dirent* e; (e = ::readdir(d));) {
    char* end = nullptr;
    long pid = std::strtol(e->d_name, &end, 10);
    if (!end || *end || pid <= 0 || pid == self) continue;
    if (proc_comm(pid) == "java") pids.push_back(static_cast<int>(pid));
  }
  ::closedir(d);
  return pids;
}

// ---- HotSpot attach over the Unix socket
std::string socket_path(int pid) { return "/tmp/.java_pid" + std::to_string(pid); }

int connect_socket(const std::string& path) {
  int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::strncpy(addr.sun_path, path.c_str(), sizeof addr.sun_path - 1);
  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) { ::close(fd); return -1; }
  return fd;
}

std::string attach_load(int pid, const std::string& jar, const std::string& status) {
  if (::kill(pid, 0) != 0) fail("Minecraft (PID " + std::to_string(pid) + ") laeuft nicht mehr");
  const std::string path = socket_path(pid);

  std::string trig[2];
  if (!exists(path)) {
    // The VM starts its attach listener when it finds .attach_pid<pid> in its working directory or /tmp
    // and receives SIGQUIT. Empty trigger files; removed again right after.
    trig[0] = "/proc/" + std::to_string(pid) + "/cwd/.attach_pid" + std::to_string(pid);
    trig[1] = "/tmp/.attach_pid" + std::to_string(pid);
    for (auto& t : trig) {
      int fd = ::open(t.c_str(), O_WRONLY | O_CREAT, 0600);
      if (fd >= 0) ::close(fd);
      else t.clear();
    }
    if (::kill(pid, SIGQUIT) != 0) { for (auto& t : trig) if (!t.empty()) ::unlink(t.c_str()); fail("Minecraft nimmt den Auftrag nicht an"); }
    for (int i = 0; i < 100 && !exists(path); i++) ::usleep(50 * 1000); // up to ~5 s
  }
  for (auto& t : trig) if (!t.empty()) ::unlink(t.c_str());
  if (!exists(path))
    fail("Minecraft hat die Attach-Schnittstelle nicht geoeffnet. Ist sie mit -XX:+DisableAttachMechanism abgeschaltet?");

  int fd = -1;
  for (int i = 0; i < 50 && fd < 0; i++) { fd = connect_socket(path); if (fd < 0) ::usleep(40 * 1000); }
  if (fd < 0) fail("Keine Verbindung zur Attach-Schnittstelle von Java");

  const std::string req = attach_request("load", { "instrument", "false", jar + "=" + status });
  for (size_t off = 0; off < req.size();) {
    ssize_t n = ::write(fd, req.data() + off, req.size() - off);
    if (n <= 0) { ::close(fd); fail("Java nimmt den Auftrag nicht an"); }
    off += n;
  }
  std::string resp;
  char buf[4096];
  for (ssize_t n; (n = ::read(fd, buf, sizeof buf)) > 0;) resp.append(buf, n);
  ::close(fd);
  return resp;
}

int inject(int pid, const std::string& jar) {
  const std::string status = cache_dir() + "/result-" + std::to_string(::getpid()) + ".txt";
  ::unlink(status.c_str());
  const std::string resp = attach_load(pid, jar, status);
  const std::string result = read_file(status, 64 * 1024);
  ::unlink(status.c_str());

  if (result.rfind("OK", 0) == 0) {
    const std::string extra = result.size() > 3 ? result.substr(3) : "";
    std::printf("Grinch laeuft in Minecraft (PID %d)%s%s.\nDruecke im Spiel die Menuetaste.\n",
                pid, extra.empty() ? "" : ": ", extra.c_str());
    return 0;
  }
  if (result.rfind("FEHLER ", 0) == 0) { std::fprintf(stderr, "Grinch konnte nicht laden: %s\n", result.c_str() + 7); return 1; }

  std::string rest;
  const int code = attach_completion(resp, &rest);
  if (code != 0 && !rest.empty()) std::fprintf(stderr, "Java konnte Grinch nicht laden: %s\n", rest.c_str());
  else std::fprintf(stderr, "Java konnte Grinch nicht laden (Code %d).\n", code);
  return 1;
}

void usage() {
  std::printf(
    "grinch-inject-linux %s -- laedt Grinch in ein laufendes Minecraft 1.21.11 (Fabric).\n\n"
    "  grinch-inject-linux                in das laufende Minecraft laden (neueste Mod von GitHub)\n"
    "  grinch-inject-linux --pid <N>      ein bestimmtes Minecraft waehlen\n"
    "  grinch-inject-linux --jar <datei>  diese Mod-JAR nehmen statt herunterzuladen\n"
    "  grinch-inject-linux --list         laufende Minecraft-Prozesse zeigen\n\n"
    "Danach im Spiel die Menuetaste druecken. Starte Minecraft als normales Fabric-Profil\n"
    "ohne Grinch in mods/; mit der Mod in mods/ brauchst du dieses Programm nicht.\n",
    GRINCH_VERSION);
}

} // namespace

int main(int argc, char** argv) {
  int pid = 0;
  std::string jar;
  bool list = false;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--help" || a == "-h") { usage(); return 0; }
    else if (a == "--version" || a == "-V") { std::printf("%s\n", GRINCH_VERSION); return 0; }
    else if (a == "--list") list = true;
    else if (a == "--pid" && i + 1 < argc) pid = std::atoi(argv[++i]);
    else if (a == "--jar" && i + 1 < argc) jar = argv[++i];
    else { std::fprintf(stderr, "Unbekannte Option: %s\n\n", a.c_str()); usage(); return 2; }
  }

  try {
    std::vector<int> candidates;
    if (list || pid == 0) {
      for (int p : java_pids()) if (looks_like_minecraft(p)) candidates.push_back(p);
    }
    if (list) {
      if (candidates.empty()) std::printf("Kein laufendes Minecraft gefunden.\n");
      else { std::printf("Laufende Minecraft-Prozesse:\n"); for (int p : candidates) std::printf("  PID %d\n", p); }
      return 0;
    }
    if (pid == 0) {
      if (candidates.empty()) fail("Kein laufendes Minecraft gefunden. Starte ein Fabric-Profil 1.21.11 und versuche es erneut.");
      if (candidates.size() > 1) {
        std::string msg = "Mehrere Minecraft laufen. Waehle eines mit --pid <N>:";
        for (int p : candidates) msg += "\n  PID " + std::to_string(p);
        fail(msg);
      }
      pid = candidates.front();
    }
    if (jar.empty()) jar = latest_jar();
    else if (!exists(jar)) fail("Die Mod-JAR gibt es nicht: " + jar);

    // the VM takes the path as given; keep it absolute so the game's working directory does not matter
    if (!jar.empty() && jar[0] != '/') {
      char cwd[4096];
      if (::getcwd(cwd, sizeof cwd)) jar = std::string(cwd) + "/" + jar;
    }
    return inject(pid, jar);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }
}
