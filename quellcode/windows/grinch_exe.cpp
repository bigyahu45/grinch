// Grinch.exe: starts Grinch in a Minecraft 1.21.11 (Fabric) that is already running.
//
// It asks the game's Java VM to load the mod JAR as an agent, over HotSpot's own attach interface: the
// same steps as com.sun.tools.attach in the JDK (a short thread in the game calls JVM_EnqueueOperation,
// the VM answers on a named pipe). Nothing is hidden: the JAR is a normal file in
// %LOCALAPPDATA%\Grinch\inject, and a VM started with -XX:+DisableAttachMechanism refuses.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Game { DWORD pid; std::wstring title; std::wstring jvmPath; uint64_t jvmBase; };
struct Handle {
  HANDLE h;
  explicit Handle(HANDLE x) : h(x == INVALID_HANDLE_VALUE ? nullptr : x) {}
  ~Handle() { if (h) CloseHandle(h); }
  Handle(const Handle&) = delete;
  operator HANDLE() const { return h; }
};

std::string utf8(const std::wstring& w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }
// UTF-8 text to the console as UTF-16 (printf would send single bytes and break umlauts), or unchanged into a pipe or file.
void say(const char* format, ...) {
  char text[2048];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof text, format, args);
  va_end(args);
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode, n;
  wchar_t wide[2048];
  if (GetConsoleMode(out, &mode)) WriteConsoleW(out, wide, (DWORD)MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 2048) - 1, &n, nullptr);
  else { std::fputs(text, stdout); std::fflush(stdout); }
}

[[noreturn]] void failCode(const std::string& what) { fail(what + " (Windows-Fehler " + std::to_string(GetLastError()) + ")"); }

// ---- find the game: a GLFW window whose process has a Java VM in it
bool findJvm(Game& g) {
  Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, g.pid));
  if (!snap) return false;
  MODULEENTRY32W m{};
  m.dwSize = sizeof m;
  for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m))
    if (!_wcsicmp(m.szModule, L"jvm.dll")) { g.jvmPath = m.szExePath; g.jvmBase = (uint64_t)m.modBaseAddr; return true; }
  return false;
}
BOOL CALLBACK onWindow(HWND w, LPARAM p) {
  wchar_t cls[64] = {}, title[256] = {};
  if (!IsWindowVisible(w) || !GetClassNameW(w, cls, 64) || wcsncmp(cls, L"GLFW", 4)) return TRUE;
  GetWindowTextW(w, title, 256);
  auto& games = *reinterpret_cast<std::vector<Game>*>(p);
  Game g{};
  GetWindowThreadProcessId(w, &g.pid);
  g.title = title;
  for (auto& o : games) if (o.pid == g.pid) return TRUE;
  if (findJvm(g)) games.push_back(g);
  else if (GetLastError() == ERROR_ACCESS_DENIED) { games.push_back(g); } // reported when it is chosen
  return TRUE;
}
std::vector<Game> findGames() {
  std::vector<Game> games;
  EnumWindows(onWindow, reinterpret_cast<LPARAM>(&games));
  return games;
}

// ---- the mod JAR out of this EXE
std::wstring dataDir() {
  wchar_t local[MAX_PATH] = {};
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  if (!n || n >= MAX_PATH) fail("LOCALAPPDATA ist nicht gesetzt");
  std::wstring dir = std::wstring(local) + L"\\Grinch";
  CreateDirectoryW(dir.c_str(), nullptr);
  dir += L"\\inject";
  CreateDirectoryW(dir.c_str(), nullptr);
  // the VM takes the path in the system code page: use the short form when a user name has umlauts
  for (wchar_t c : dir) if (c > 126) {
    wchar_t shortDir[MAX_PATH] = {};
    DWORD k = GetShortPathNameW(dir.c_str(), shortDir, MAX_PATH);
    if (k && k < MAX_PATH) dir = shortDir;
    break;
  }
  for (wchar_t c : dir) if (c > 126) fail("Der Ordner " + utf8(dir) + " enth\xC3\xA4lt Sonderzeichen, mit denen Java hier nicht umgehen kann");
  return dir;
}
std::wstring unpackJar(const std::wstring& dir) {
  HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(1), (LPCWSTR)RT_RCDATA);
  HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
  const void* data = h ? LockResource(h) : nullptr;
  DWORD size = r ? SizeofResource(nullptr, r) : 0;
  if (!data || !size) fail("In dieser EXE fehlt die Mod");
  // a new name each time: a game that is still running keeps the last one locked
  WIN32_FIND_DATAW old{};
  HANDLE f = FindFirstFileW((dir + L"\\grinch-*.jar").c_str(), &old);
  if (f != INVALID_HANDLE_VALUE) {
    do DeleteFileW((dir + L"\\" + old.cFileName).c_str()); while (FindNextFileW(f, &old));
    FindClose(f);
  }
  std::wstring path = dir + L"\\grinch-" + std::to_wstring(GetTickCount64()) + L".jar";
  Handle out(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr));
  DWORD done = 0;
  if (!out || !WriteFile(out, data, size, &done, nullptr) || done != size) failCode("Die Mod l\xC3\xA4sst sich nicht nach " + utf8(path) + " schreiben");
  return path;
}

// ---- HotSpot attach
struct Request { // read by the code below, layout fixed
  uint64_t enqueue, cmd, arg0, arg1, arg2, pipe;
  char text[5][1024];
};
const unsigned char kCall[] = { // DWORD WINAPI (Request* r) { return r->enqueue(r->cmd, r->arg0, r->arg1, r->arg2, r->pipe); }
  0x48,0x83,0xEC,0x38,            // sub  rsp, 38h
  0x48,0x89,0xC8,                 // mov  rax, rcx
  0x48,0x8B,0x48,0x08,            // mov  rcx, [rax+8]
  0x48,0x8B,0x50,0x10,            // mov  rdx, [rax+10h]
  0x4C,0x8B,0x40,0x18,            // mov  r8,  [rax+18h]
  0x4C,0x8B,0x48,0x20,            // mov  r9,  [rax+20h]
  0x4C,0x8B,0x50,0x28,            // mov  r10, [rax+28h]
  0x4C,0x89,0x54,0x24,0x20,       // mov  [rsp+20h], r10
  0xFF,0x10,                      // call [rax]
  0x48,0x83,0xC4,0x38,            // add  rsp, 38h
  0xC3                            // ret
};

uint64_t enqueueAddress(const Game& g) {
  HMODULE local = LoadLibraryExW(g.jvmPath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES); // only to read the export table
  if (!local) failCode("jvm.dll l\xC3\xA4sst sich nicht lesen");
  FARPROC f = GetProcAddress(local, "JVM_EnqueueOperation");
  uint64_t offset = f ? (uint64_t)f - (uint64_t)local : 0;
  FreeLibrary(local);
  if (!offset) fail("Dieses Java hat keine Attach-Schnittstelle");
  return g.jvmBase + offset;
}

std::string attach(const Game& g, const std::vector<std::string>& args) {
  Handle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE, FALSE, g.pid));
  if (!process) {
    if (GetLastError() == ERROR_ACCESS_DENIED) fail("Kein Zugriff auf Minecraft. L\xC3\xA4uft es als Administrator oder unter einem anderen Benutzer? Dann Grinch.exe genauso starten");
    failCode("Minecraft l\xC3\xA4sst sich nicht \xC3\xB6""ffnen");
  }
  std::string pipeName = "\\\\.\\pipe\\grinch-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
  Handle pipe(CreateNamedPipeA(pipeName.c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
                               PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 8192, 0, nullptr));
  if (!pipe) failCode("Die Verbindung zu Java l\xC3\xA4sst sich nicht anlegen");

  static Request req{};
  std::vector<std::string> text = args;
  text.push_back(pipeName);
  for (size_t i = 0; i < 5; i++) {
    if (text[i].size() >= 1024) fail("Der Pfad der Mod ist zu lang");
    std::strcpy(req.text[i], text[i].c_str());
  }
  void* data = VirtualAllocEx(process, nullptr, sizeof req, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  void* code = VirtualAllocEx(process, nullptr, sizeof kCall, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!data || !code) failCode("Kein Speicher in Minecraft");
  auto at = [&](int i) { return (uint64_t)data + offsetof(Request, text) + 1024 * i; };
  req.enqueue = enqueueAddress(g);
  req.cmd = at(0); req.arg0 = at(1); req.arg1 = at(2); req.arg2 = at(3); req.pipe = at(4);
  DWORD oldProtect = 0;
  if (!WriteProcessMemory(process, data, &req, sizeof req, nullptr) || !WriteProcessMemory(process, code, kCall, sizeof kCall, nullptr) ||
      !VirtualProtectEx(process, code, sizeof kCall, PAGE_EXECUTE_READ, &oldProtect)) failCode("Minecraft nimmt den Auftrag nicht an");
  FlushInstructionCache(process, code, sizeof kCall);

  Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  OVERLAPPED wait{};
  wait.hEvent = event;
  auto finish = [&](BOOL ok, DWORD ms, DWORD& n) -> BOOL { // completes an overlapped call or gives up after ms
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
      if (WaitForSingleObject(event, ms) != WAIT_OBJECT_0) { CancelIo(pipe); GetOverlappedResult(pipe, &wait, &n, TRUE); SetLastError(ERROR_TIMEOUT); return FALSE; }
      return GetOverlappedResult(pipe, &wait, &n, FALSE);
    }
    return ok || GetLastError() == ERROR_PIPE_CONNECTED;
  };
  DWORD n = 0;
  BOOL connecting = ConnectNamedPipe(pipe, &wait);
  DWORD connectError = connecting ? 0 : GetLastError();

  Handle thread(CreateRemoteThread(process, nullptr, 0, (LPTHREAD_START_ROUTINE)code, data, 0, nullptr));
  if (!thread) failCode("Minecraft nimmt den Auftrag nicht an");
  if (WaitForSingleObject(thread, 10000) != WAIT_OBJECT_0) fail("Minecraft antwortet nicht"); // its memory stays: the thread still uses it
  DWORD result = 1;
  GetExitCodeThread(thread, &result);
  VirtualFreeEx(process, code, 0, MEM_RELEASE);
  VirtualFreeEx(process, data, 0, MEM_RELEASE);
  if (result) fail("Java lehnt ab (Code " + std::to_string(result) + "). Attach ist in diesem Profil vermutlich abgeschaltet (-XX:+DisableAttachMechanism)");

  SetLastError(connectError);
  if (!finish(connecting, 30000, n)) fail("Java hat nicht geantwortet");
  std::string answer;
  for (char buf[512];;) {
    ResetEvent(event);
    n = 0;
    BOOL ok = ReadFile(pipe, buf, sizeof buf, &n, &wait);
    if (!finish(ok, 60000, n) ) { if (GetLastError() == ERROR_TIMEOUT) fail("Java hat nicht zu Ende geantwortet"); break; }
    if (ok) GetOverlappedResult(pipe, &wait, &n, FALSE);
    if (!n) break;
    answer.append(buf, n);
  }
  return answer;
}

std::string readFile(const std::wstring& path) {
  std::string s;
  Handle f(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
  char buf[1024];
  for (DWORD n = 0; f && ReadFile(f, buf, sizeof buf, &n, nullptr) && n;) s.append(buf, n);
  return s;
}

void inject(const Game& g) {
  if (g.jvmPath.empty()) fail("Kein Zugriff auf Minecraft. L\xC3\xA4uft es als Administrator? Dann Grinch.exe genauso starten");
  const std::wstring dir = dataDir(), jar = unpackJar(dir), status = dir + L"\\result.txt";
  DeleteFileW(status.c_str());
  std::string answer = attach(g, { "load", "instrument", "false", utf8(jar) + "=" + utf8(status) });
  std::string result = readFile(status);
  if (result.rfind("OK", 0) == 0) { say("Fertig (%s).\n", result.size() > 3 ? result.c_str() + 3 : "ok"); return; }
  if (result.rfind("FEHLER ", 0) == 0) fail(result.substr(7));
  for (char& c : answer) if (c == '\n' || c == '\r') c = ' ';
  fail("Java konnte Grinch nicht laden: " + answer);
}
} // namespace

int wmain(int argc, wchar_t** argv) {
  bool pause = true;
  for (int i = 1; i < argc; i++) if (!wcscmp(argv[i], L"--no-pause")) pause = false;
  say("Grinch %s f\xC3\xBCr Minecraft 1.21.11 (Fabric)\n\n", GRINCH_VERSION);
  int code = 0;
  try {
    std::vector<Game> games = findGames();
    if (games.empty()) say("Warte auf Minecraft ... (Fenster schlie\xC3\x9F""en bricht ab)\n");
    while (games.empty()) { Sleep(1000); games = findGames(); }
    size_t pick = 0;
    if (games.size() > 1) {
      for (size_t i = 0; i < games.size(); i++) say("  %zu: %s (Prozess %lu)\n", i + 1, utf8(games[i].title).c_str(), games[i].pid);
      say("Welches Minecraft? Nummer: ");
        unsigned n = 0;
      if (std::scanf("%u", &n) != 1 || n < 1 || n > games.size()) fail("Diese Nummer gibt es nicht");
      std::getchar();
      pick = n - 1;
    }
    say("Lade Grinch in \"%s\" (Prozess %lu) ...\n", utf8(games[pick].title).c_str(), games[pick].pid);
    inject(games[pick]);
    say("In einer Welt \xC3\xB6""ffnet Rechte Shift das Men\xC3\xBC.\n");
  } catch (const std::exception& e) {
    say("\nFehler: %s\n", e.what());
    code = 1;
  }
  if (pause) { say("\nEnter schlie\xC3\x9Ft dieses Fenster."); std::getchar(); }
  return code;
}
