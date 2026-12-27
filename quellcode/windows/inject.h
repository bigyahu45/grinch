#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

struct Game { DWORD pid; std::wstring title; std::wstring jvmPath; uint64_t jvmBase; };
std::vector<Game> findGames();
std::string inject(const Game& g); // blocks; which hooks are in place (UTF-8), throws std::runtime_error with a German message
