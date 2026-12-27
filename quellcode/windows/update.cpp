#include "update.h"
#include "inject.h"
#include "manifest.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <cstdio>
#include <stdexcept>
#include <vector>

#ifndef GRINCH_UPDATE_URL
#define GRINCH_UPDATE_URL L"https://api.github.com/repos/bigyahu45/grinch/contents/"
#endif

namespace {
constexpr size_t kMaxExe = 64u << 20;
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

struct Web { // closes itself
  HINTERNET h;
  explicit Web(HINTERNET x) : h(x) {}
  ~Web() { if (h) WinHttpCloseHandle(h); }
  Web(const Web&) = delete;
  operator HINTERNET() const { return h; }
};

std::string get(const std::wstring& path, size_t limit) {
  const std::wstring url = GRINCH_UPDATE_URL + path;
  URL_COMPONENTS u{};
  wchar_t host[256] = {}, file[1024] = {};
  u.dwStructSize = sizeof u;
  u.lpszHostName = host; u.dwHostNameLength = 256;
  u.lpszUrlPath = file; u.dwUrlPathLength = 1024;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) fail("Die Adresse f\xC3\xBCr Updates stimmt nicht");
  Web session(WinHttpOpen(L"grinch-exe", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session) fail("Keine Verbindung zu GitHub");
  WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);
  Web connection(WinHttpConnect(session, host, u.nPort, 0));
  Web request(connection ? WinHttpOpenRequest(connection, L"GET", file, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr);
  if (!request) fail("Keine Verbindung zu GitHub");
  DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
  if (!WinHttpSendRequest(request, L"Accept: application/vnd.github.raw+json\r\nCache-Control: no-cache\r\n", (DWORD)-1, nullptr, 0, 0, 0) ||
      !WinHttpReceiveResponse(request, nullptr)) fail("Keine Verbindung zu GitHub");
  DWORD code = 0, size = sizeof code;
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &size, nullptr);
  if (code != 200) fail("GitHub antwortet mit Code " + std::to_string(code));
  std::string out;
  std::vector<char> buf(64 * 1024);
  for (DWORD n = 0;;) {
    if (!WinHttpReadData(request, buf.data(), (DWORD)buf.size(), &n)) fail("Der Download ist abgebrochen");
    if (!n) break;
    out.append(buf.data(), n);
    if (out.size() > limit) fail("Der Download ist zu gro\xC3\x9F");
  }
  return out;
}

std::string sha256(const std::string& data) {
  unsigned char hash[32];
  BCRYPT_ALG_HANDLE alg = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) return "";
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = !BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) &&
            !BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) && !BCryptFinishHash(h, hash, 32, 0);
  if (h) BCryptDestroyHash(h);
  BCryptCloseAlgorithmProvider(alg, 0);
  std::string out;
  char hex[3];
  for (int i = 0; ok && i < 32; i++) { std::snprintf(hex, 3, "%02x", hash[i]); out += hex; }
  return out;
}

std::wstring self() {
  std::wstring p(32768, 0);
  p.resize(GetModuleFileNameW(nullptr, p.data(), (DWORD)p.size()));
  return p;
}
bool write(const std::wstring& path, const std::string& data) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = WriteFile(f, data.data(), (DWORD)data.size(), &n, nullptr) && n == data.size() && FlushFileBuffers(f);
  CloseHandle(f);
  if (!ok) DeleteFileW(path.c_str());
  return ok;
}
// A running EXE cannot be overwritten, but renamed.
bool replace(const std::wstring& path, const std::string& data) {
  const std::wstring fresh = path + L".neu", old = path + L".alt";
  if (!write(fresh, data)) return false;
  DeleteFileW(old.c_str());
  const bool there = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
  if (there && !MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(fresh.c_str()); return false; }
  if (MoveFileExW(fresh.c_str(), path.c_str(), 0)) return true;
  if (there) MoveFileExW(old.c_str(), path.c_str(), 0); // back to how it was
  DeleteFileW(fresh.c_str());
  return false;
}
} // namespace

Update findUpdate() {
  const std::string m = get(L"jars/latest.properties", 64 * 1024);
  Update u{ manifest::value(m, "version"), manifest::value(m, "exe.sha256") };
  if (!manifest::isVersion(u.version) || !manifest::isSha256(u.sha256)) fail("Die Angaben zur neuesten Version sind unlesbar");
  if (!manifest::newer(u.version, GRINCH_VERSION)) u.version.clear();
  return u;
}

std::wstring installUpdate(const Update& u) {
  const std::string exe = get(L"injectebles/Grinch.exe", kMaxExe);
  if (exe.rfind("MZ", 0) != 0 || sha256(exe) != u.sha256) fail("Der Download ist besch\xC3\xA4" "digt");
  const std::wstring here = self();
  if (replace(here, exe)) return here;
  wchar_t local[MAX_PATH] = {};
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  if (n && n < MAX_PATH) {
    const std::wstring dir = std::wstring(local) + L"\\Grinch";
    CreateDirectoryW(dir.c_str(), nullptr);
    if (replace(dir + L"\\Grinch.exe", exe)) return dir + L"\\Grinch.exe";
  }
  fail("Die neue Version l\xC3\xA4sst sich nicht speichern");
}

std::wstring downloadMod() {
  const std::string m = get(L"jars/latest.properties", 64 * 1024);
  const std::string name = manifest::value(m, "release.file"), hash = manifest::value(m, "release.sha256");
  if (!manifest::isJar(name) || !manifest::isSha256(hash)) fail("Die Angaben zur neuesten Version sind unlesbar");
  const std::wstring file(name.begin(), name.end()); // plain ASCII, see isJar
  const std::string jar = get(L"jars/" + file, kMaxExe);
  if (jar.rfind("PK", 0) != 0 || sha256(jar) != hash) fail("Der Download ist besch\xC3\xA4" "digt");
  PWSTR dir = nullptr;
  std::wstring path;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_CREATE, nullptr, &dir))) path = std::wstring(dir) + L"\\" + file;
  CoTaskMemFree(dir);
  const std::wstring fresh = path + L".neu"; // never half a JAR under the real name
  if (path.empty() || !write(fresh, jar)) fail("Die Datei l\xC3\xA4sst sich nicht in deinen Downloads speichern");
  if (!MoveFileExW(fresh.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(fresh.c_str());
    fail("Die Datei l\xC3\xA4sst sich nicht in deinen Downloads speichern");
  }
  return path;
}

void cleanUpdate() {
  const std::wstring old = self() + L".alt";
  for (int i = 0; i < 20 && GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(old.c_str()); i++) Sleep(250); // the old one is just ending
}
