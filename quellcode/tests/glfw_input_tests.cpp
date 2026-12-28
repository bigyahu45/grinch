// Exercises internal/glfw_input.cpp against a fake GLFW: callback chaining, swallowing while the
// menu is open, re-chaining when the game replaces a callback, and restoring on uninstall.
#include "internal/internal.h"
#include "internal/glfw_api.h"
#include "core/client.h"
#include "core/keys.h"
#include "imgui.h"
#include <cstdio>
#include <cstdlib>

namespace grinch::internal { void* g_window = nullptr; bool acceptsInput() { return true; } }
using namespace grinch;
namespace gl = grinch::glfw;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static gl::KeyFun gKey; static gl::CharFun gChar; static gl::MouseButtonFun gMouse;
static gl::ScrollFun gScroll; static gl::CursorPosFun gCursor;
static int gameKeys = 0, gameChars = 0, gameMouse = 0, gameScroll = 0, gameCursor = 0, game2Keys = 0;
static int dummyWindow;
static void* W() { return &dummyWindow; }

static void gameKey(gl::Window*, int, int, int, int) { ++gameKeys; }
static void game2Key(gl::Window*, int, int, int, int) { ++game2Keys; }
static void gameCharCb(gl::Window*, unsigned) { ++gameChars; }
static void gameMouseCb(gl::Window*, int, int, int) { ++gameMouse; }
static void gameScrollCb(gl::Window*, double, double) { ++gameScroll; }
static void gameCursorCb(gl::Window*, double, double) { ++gameCursor; }

// Another mod that wraps whatever callback is current, i.e. ours (imgui-java style).
static gl::MouseButtonFun modPrev; static int modMouse = 0;
static void modMouseCb(gl::Window* w, int b, int a, int m) {
  if (++modMouse > 100) { std::puts("FAIL: callback loop, the game never gets the click"); std::exit(1); }
  if (modPrev) modPrev(w, b, a, m);
}

template <typename F> static F swap(F& slot, F next) { F old = slot; slot = next; return old; }

int main() {
  gl::api.getWindowSize = [](gl::Window*, int* w, int* h) { *w = 1280; *h = 720; };
  gl::api.getFramebufferSize = [](gl::Window*, int* w, int* h) { *w = 2560; *h = 1440; };
  gl::api.getCursorPos = [](gl::Window*, double* x, double* y) { *x = 100; *y = 50; };
  gl::api.setKeyCallback = [](gl::Window*, gl::KeyFun f) { return swap(gKey, f); };
  gl::api.setCharCallback = [](gl::Window*, gl::CharFun f) { return swap(gChar, f); };
  gl::api.setMouseButtonCallback = [](gl::Window*, gl::MouseButtonFun f) { return swap(gMouse, f); };
  gl::api.setScrollCallback = [](gl::Window*, gl::ScrollFun f) { return swap(gScroll, f); };
  gl::api.setCursorPosCallback = [](gl::Window*, gl::CursorPosFun f) { return swap(gCursor, f); };
  gKey = gameKey; gChar = gameCharCb; gMouse = gameMouseCb; gScroll = gameScrollCb; gCursor = gameCursorCb;

  ImGui::CreateContext();
  ImGui::GetIO().Fonts->AddFontDefault();
  internal::g_window = W();
  CHECK(internal::initInputPlatform(W()));
  CHECK(gKey == gameKey); // nothing hooked before a world is joined
  CHECK(internal::installInput(W()));
  CHECK(gKey != gameKey && gKey != nullptr);   // ours is installed

  // menu closed: everything reaches the game
  client().setMenuOpen(false);
  gKey(W(), keys::K_W, 0, gl::PRESS, 0);
  gChar(W(), 'a'); gMouse(W(), 0, gl::PRESS, 0); gScroll(W(), 0, 1); gCursor(W(), 5, 5);
  CHECK(gameKeys == 1 && gameChars == 1 && gameMouse == 1 && gameScroll == 1 && gameCursor == 1);
  CHECK(client().keyDown(keys::K_W));

  // the menu key opens the menu and that very press is swallowed
  gKey(W(), client().menuKey, 0, gl::PRESS, 0);
  CHECK(client().menuOpen.load());
  CHECK(gameKeys == 1);

  // menu open: events are swallowed and feed ImGui
  gKey(W(), keys::K_A, 0, gl::PRESS, 0);
  gChar(W(), 'x'); gMouse(W(), 0, gl::PRESS, 0); gScroll(W(), 0, 1); gCursor(W(), 7, 7);
  CHECK(gameKeys == 1 && gameChars == 1 && gameMouse == 1 && gameScroll == 1 && gameCursor == 1);

  internal::inputNewFrame();
  ImGuiIO& io = ImGui::GetIO();
  CHECK(io.DisplaySize.x == 1280 && io.DisplaySize.y == 720);
  CHECK(io.DisplayFramebufferScale.x == 2.0f && io.DisplayFramebufferScale.y == 2.0f);

  // key release of the menu key while open stays in the menu; then it closes again
  gKey(W(), client().menuKey, 0, 0, 0);
  gKey(W(), client().menuKey, 0, gl::PRESS, 0);
  CHECK(!client().menuOpen.load());

  gKey(W(), client().menuKey, 0, 0, 0);
  CHECK(gameKeys == 1); // neither side sees half a key press
  gKey(W(), keys::K_A, 0, 0, 0); // still held when the menu closed: the game took it as pressed
  CHECK(gameKeys == 2);
  gameKeys = 1;

  // chat, inventory or any other screen: the menu key and hotkeys belong to the game
  client().screenOpen = true;
  gKey(W(), client().menuKey, 0, gl::PRESS, 0);
  gKey(W(), client().menuKey, 0, 0, gl::MOD_SHIFT);
  CHECK(!client().menuOpen.load() && gameKeys == 3);
  client().screenOpen = false;

  // Esc works every time, not every second time; the game never sees it; walking stops
  auto frame = [&] { internal::inputNewFrame(); ImGui::NewFrame(); ImGui::EndFrame(); };
  { unsigned char* px; int w, h; io.Fonts->GetTexDataAsRGBA32(&px, &w, &h); }
  for (int i = 0; i < 8; i++) frame(); // drain what the checks above queued
  for (int round = 0; round < 3; round++) {
    gKey(W(), keys::K_D, 0, gl::PRESS, 0);
    int before = gameKeys;
    gKey(W(), client().menuKey, 0, gl::PRESS, 0);
    CHECK(client().menuOpen.load());
    gKey(W(), keys::K_D, 0, 0, gl::MOD_SHIFT);
    CHECK(gameKeys == before + 1); // D was pressed in the game, so the game gets its release
    gKey(W(), client().menuKey, 0, 0, gl::MOD_SHIFT);
    for (int i = 0; i < 4; i++) frame();
    CHECK(!io.KeyShift); // or the wheel would scroll sideways
    gKey(W(), keys::K_ESCAPE, 0, gl::PRESS, 0);
    internal::inputNewFrame(); ImGui::NewFrame();
    CHECK(ImGui::IsKeyPressed(ImGuiKey_Escape, false));
    ImGui::EndFrame();
    client().setMenuOpen(false);
    gKey(W(), keys::K_ESCAPE, 0, gl::REPEAT, 0);
    gKey(W(), keys::K_ESCAPE, 0, 0, 0);
    for (int i = 0; i < 4; i++) frame();
    CHECK(!ImGui::IsKeyDown(ImGuiKey_Escape) && gameKeys == before + 1);
  }

  // side buttons are keys: they start macros, can be picked in the menu and be the menu key
  {
    client().handleMouseButton(0, false); // what the checks above left down
    const int before = gameMouse;
    Macro& m = client().macros.add();
    const int id = m.id;
    m.key = keys::K_MOUSE_4;
    m.delayMin = m.delayMax = 0;
    m.steps = { { MacroStep::Press, keys::K_MOUSE_5 } };
    PlayerInfo self;
    uint64_t now = 1000;
    auto step = [&] { client().macros.frame(now += 60, false, self, [](int k) { return client().keyDown(k); }, client().sendKey); };
    gMouse(W(), 3, gl::PRESS, 0);
    CHECK(gameMouse == before + 1 && client().keyDown(keys::K_MOUSE_4) && !client().keyDown(keys::K_MOUSE_5));
    step();
    CHECK(client().macros.running(id) && gameMouse == before + 2); // the step reached the game as a mouse button
    gMouse(W(), 3, 0, 0);
    for (int i = 0; i < 4; i++) step();
    CHECK(gameMouse == before + 4 && !client().macros.running(id) && !client().keyDown(keys::K_MOUSE_4));
    client().macros.remove(id);

    client().setMenuOpen(true);
    const uint64_t seq = client().keySeq.load();
    gMouse(W(), 4, gl::PRESS, 0); gMouse(W(), 4, 0, 0);
    CHECK(client().keySeq.load() == seq + 1 && client().lastKey.load() == keys::K_MOUSE_5 && gameMouse == before + 4);
    client().setMenuOpen(false);

    const int key = client().menuKey;
    client().menuKey = keys::K_MOUSE_5;
    client().menuTyping = true; // not a letter for a text field
    gMouse(W(), 4, gl::PRESS, 0); gMouse(W(), 4, 0, 0);
    CHECK(client().menuOpen.load());
    gMouse(W(), 4, gl::PRESS, 0); gMouse(W(), 4, 0, 0);
    CHECK(!client().menuOpen.load() && gameMouse == before + 4);
    client().menuTyping = false;
    client().menuKey = key;
    CHECK(keys::name(keys::K_MOUSE_4) == "Mouse 4" && keys::name(keys::K_MOUSE_8) == "Mouse 8");
  }

  // the game re-registers its own key callback: refreshInput re-chains in front of it
  gKey = game2Key;
  internal::refreshInput(W());
  CHECK(gKey != game2Key);
  gKey(W(), keys::K_S, 0, gl::PRESS, 0);
  CHECK(game2Keys == 1);

  // another mod wraps our mouse callback, then we re-chain in front: no loop, one click each
  gameMouse = 0;
  modPrev = swap(gMouse, (gl::MouseButtonFun)modMouseCb);
  for (int i = 0; i < 3; i++) internal::refreshInput(W());
  gMouse(W(), 0, gl::PRESS, 0);
  CHECK(modMouse == 1 && gameMouse == 1);

  // uninstall puts the game's callbacks back
  internal::uninstallInput(W());
  CHECK(gKey == game2Key && gChar == gameCharCb && gMouse == modMouseCb);

  // outside a world the game (and the other mod) get everything, the menu key does nothing
  gMouse(W(), 0, gl::PRESS, 0);
  CHECK(modMouse == 2 && gameMouse == 2);
  gKey(W(), client().menuKey, 0, gl::PRESS, 0);
  CHECK(!client().menuOpen.load() && game2Keys == 2);
  CHECK(!client().keyDown(keys::K_W) && !client().mouseDown(0));

  // joining a world again
  CHECK(internal::installInput(W()));
  gMouse(W(), 0, gl::PRESS, 0);
  CHECK(modMouse == 3 && gameMouse == 3);
  gKey(W(), client().menuKey, 0, gl::PRESS, 0);
  CHECK(client().menuOpen.load() && game2Keys == 2);
  client().setMenuOpen(false);
  internal::uninstallInput(W());
  gMouse(W(), 0, gl::PRESS, 0);
  CHECK(modMouse == 4 && gameMouse == 4);

  ImGui::DestroyContext();
  if (failures) return 1;
  std::puts("GLFW input chain checks passed");
  return 0;
}
