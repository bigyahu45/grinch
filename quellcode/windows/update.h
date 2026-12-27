#pragma once
#include <functional>
#include <string>

// Grinch.exe keeps itself up to date: one file, the mod JAR is inside it, so a new EXE is also a new Grinch.
struct Update {
  std::string version; // empty: this is the newest one
  std::string sha256;
};
// Both block and throw std::runtime_error with a German message.
Update findUpdate();
// Downloads and checks the new EXE and puts it in place of this one (the old file goes at the next start).
// Returns the file to start: next to this one, or in %LOCALAPPDATA%\Grinch where the folder is read-only.
std::wstring installUpdate(const Update& u);
// Downloads the newest mod JAR into the Downloads folder and checks it. Returns where it is.
std::wstring downloadMod();
// Removes what the last update left behind.
void cleanUpdate();
