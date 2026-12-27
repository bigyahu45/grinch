// Reading jars/latest.properties. No Windows in here: tests/manifest_tests.cpp runs on Linux too.
#pragma once
#include <string>

namespace manifest {
inline std::string value(const std::string& text, const std::string& key) {
  for (size_t at = 0; at < text.size();) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(at, end - at);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind(key + "=", 0) == 0) return line.substr(key.size() + 1);
    at = end + 1;
  }
  return "";
}
inline bool isVersion(const std::string& v) {
  if (v.empty() || v.size() > 24) return false;
  int digits = 0;
  for (char c : v) {
    if (c >= '0' && c <= '9') { if (++digits > 6) return false; }
    else if (c == '.' && digits) digits = 0;
    else return false;
  }
  return digits > 0;
}
// "0.9" < "0.10"
inline bool newer(const std::string& a, const std::string& b) {
  if (!isVersion(a) || !isVersion(b)) return false;
  for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
    int x = 0, y = 0;
    while (i < a.size() && a[i] != '.') x = x * 10 + (a[i++] - '0');
    while (j < b.size() && b[j] != '.') y = y * 10 + (b[j++] - '0');
    i++; j++;
    if (x != y) return x > y;
  }
  return false;
}
inline bool isSha256(const std::string& s) {
  return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}
// Becomes a file name on this computer: no folders, nothing but a Grinch JAR.
inline bool isJar(const std::string& s) {
  return s.size() > 11 && s.size() < 64 && s.rfind("grinch-", 0) == 0 && s.compare(s.size() - 4, 4, ".jar") == 0 &&
         s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-") == std::string::npos;
}
} // namespace manifest
