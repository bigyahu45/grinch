// Test builds only, see trace.h. One script line per command:
//   chat <text>          send chat or a /command
//   wait <ms>
//   begin <id> [<setting>=<value> ...]   everything off, defaults, then this module on
//   key <glfw> <0|1>     a key as the input hook reports it, also held in the game
//   mouse <0|1|2> <0|1>  the same for a mouse button
//   rot <yaw> <pitch>    slot <0-8>    open (inventory key)
//   macros <json>        the player's own macros, as in the profile
//   menu <0|1>           opens or closes the menu
//   tour <dir> <a> <b>   a picture of the settings of module a to b-1 in the menu, one more for every 380 px of scrolling
//   all <0|1>            every module on or off
//   perf                 frame rate and memory of the game
//   sh <command>         a shell command next to the game
//   inv                  one line: whole inventory, open container, speed, last chat lines
//   end                  one result line: the module's actions, draw calls and toasts
#include "internal/trace.h"
#include "internal/internal.h"
#ifdef GRINCH_TRACE
#include "core/client.h"
#include "core/keys.h"
#include "core/interop/mcapi.h"
#include "modules/managers.h"
#include <fstream>
#include <map>
#include <sstream>

namespace grinch { std::string finderReport(); void finderRescan(); }
namespace grinch::trace {
namespace {
std::map<std::string, int> g_actions;
std::map<std::string, std::string> g_last;
int g_draws = 0;
bool g_running = false;
std::string g_case;
size_t g_toasts = 0;
std::string g_tl; uint64_t g_t0 = 0;

void hit(const char* what, const std::string& arg = "") {
  if (!g_running) return;
  g_actions[what]++;
  if (!arg.empty()) g_last[what] = arg;
  g_tl += " " + std::to_string(nowMs() - g_t0) + ":" + what + (arg.empty() ? "" : "(" + arg + ")");
}
std::string n(double v) { char b[32]; std::snprintf(b, sizeof b, "%.4g", v); return b; }

struct TraceGame : InternalGame {
  using G = InternalGame;
  void attack(uint64_t h) override { hit("attack"); G::attack(h); }
  void swapAttack(uint64_t h, int s, bool b) override { hit("swapAttack", n(s)); G::swapAttack(h, s, b); }
  void leftClick() override { hit("leftClick"); G::leftClick(); }
  void useItem() override { hit("useItem", client().snap().self.heldName); G::useItem(); }
  void piercingAttack() override { hit("pierce"); G::piercingAttack(); }
  void useItemOn(Vec3 a, Vec3 b, int d) override { hit("useItemOn", client().snap().self.heldName); G::useItemOn(a, b, d); }
  void setRotation(float y, float p, bool i) override { hit("rotate"); G::setRotation(y, p, i); }
  void setKey(int k, bool d) override { if (d) hit("key", n(k)); G::setKey(k, d); }
  void setSprint(bool on) override { hit("sprint", on ? "on" : "off"); G::setSprint(on); }
  void dropHeld(bool a) override { hit("drop"); G::dropHeld(a); }
  void clickSlot(int s, int b, const char* t) override { hit("clickSlot", n(s) + "/" + n(b) + "/" + t); G::clickSlot(s, b, t); }
  void setHotbar(int i) override { hit("hotbar", n(i)); G::setHotbar(i); }
  void closeScreen() override { hit("closeScreen"); G::closeScreen(); }
  void setTimer(float r) override { hit("timer", n(r)); G::setTimer(r); }
  void sendChat(const std::string& m) override { hit("chat", m); G::sendChat(m); }
  void holdFakeLag(bool on) override { if (on) hit("fakeLag"); G::holdFakeLag(on); }
  void scaleVelocity(float x, float y, float z) override { hit("velocity", n(x) + "/" + n(y)); G::scaleVelocity(x, y, z); }
  bool setFreelook(bool on, float d, bool c, bool t, bool r) override { if (on) hit("freelook"); return G::setFreelook(on, d, c, t, r); }
  bool setFreecam(bool on, float s, float v, bool f) override { if (on) hit("freecam"); return G::setFreecam(on, s, v, f); }
  void setReach(float b) override { hit("reach", n(b)); G::setReach(b); }
  void setNametagsVisible(bool v) override { hit("nametags", v ? "on" : "off"); G::setNametagsVisible(v); }
  void openChat() override { hit("openChat"); G::openChat(); }
  void setChatVisible(bool v) override { hit("chatVisible"); G::setChatVisible(v); }
  void setRightClickDelay(int t) override { hit("useDelay", n(t)); G::setRightClickDelay(t); }
  void setNoJumpDelay(int t) override { hit("jumpDelay", n(t)); G::setNoJumpDelay(t); }
  void setGamma(float g) override { hit("gamma", n(g)); G::setGamma(g); }
  void setGraphicsFast(bool f) override { hit("graphics", f ? "fast" : "fancy"); G::setGraphicsFast(f); }
  void setHideGui(bool h) override { hit("hideGui"); G::setHideGui(h); }
  void setWeather(float r, float t) override { hit("weather"); G::setWeather(r, t); }
  void setAttackSpeed(float s) override { hit("attackSpeed", n(s)); G::setAttackSpeed(s); }
  void finishDestroy() override { hit("finishDestroy"); G::finishDestroy(); }
  bool localMessage(const std::string& t) override { hit("localMessage"); return G::localMessage(t); }
};

std::vector<std::string> g_lines;
size_t g_at = 0;
uint64_t g_until = 0;
bool g_loaded = false;
std::map<std::string, std::vector<Setting>> g_defaults;

std::string g_begin;
// where we are and whom we see: tells a module that does nothing from a scene that went wrong
std::string scene() {
  const GameSnapshot& s = client().snap();
  std::string o = "me " + n(s.self.pos.x) + "/" + n(s.self.pos.y) + "/" + n(s.self.pos.z) + (s.onScreen ? " SCREEN" : "") + " rot " + n(s.self.yaw) + "/" + n(s.self.pitch) + " cam " + n(s.cameraYaw) + "/" + n(s.cameraPitch);
  for (auto& e : s.entities)
    if (e.kind == EntKind::Player) o += " " + e.name + " " + n(e.pos.x) + "/" + n(e.pos.y) + "/" + n(e.pos.z) + (e.dead ? " dead" : "") + (e.usingItem ? " using" : "") + " hp" + n(e.health);
  return o + " ents=" + std::to_string(s.entities.size());
}

void applyText(Setting& s, const std::string& v) {
  switch (s.type) {
    case SettingType::Bool: s.b = v == "1"; break;
    case SettingType::Float: s.f = std::stof(v); break;
    case SettingType::Enum:
      for (size_t i = 0; i < s.options.size(); i++) if (s.options[i] == v) s.i = (int)i;
      break;
    case SettingType::Key: s.key = std::stoi(v); break;
    case SettingType::Color: s.color = (uint32_t)std::stoul(v, nullptr, 16); break;
    case SettingType::Str: s.s = v; break;
  }
}
void allOff() {
  for (auto& m : client().mm().modules) {
    if (m->enabled.load()) m->setEnabled(false);
    m->settings = g_defaults[m->id];
  }
}
void run(const std::string& line) {
  std::istringstream in(line);
  std::string op;
  in >> op;
  Game& g = game();
  std::lock_guard<std::recursive_mutex> lk(client().mm().mtx);
  if (op == "chat") { std::string t; std::getline(in >> std::ws, t); g.sendChat(t); }
  else if (op == "wait") { int ms = 0; in >> ms; g_until = nowMs() + ms; }
  else if (op == "key") { int k = 0, d = 0; in >> k >> d; client().handleKey(k, d != 0, true); g.setKey(k, d != 0); }
  else if (op == "mouse") {
    int b = 0, d = 0; in >> b >> d;
    if (!client().handleMouseButton(b, d != 0) && d) { hit("swallowed"); return; } // a module kept it from the game
    g.setKey(keys::K_MOUSE_LEFT + b, d != 0);
    if (d && b == 0) { uint64_t t = g.crosshairEntity(); if (t) g.attack(t); else g.leftClick(); }
    if (d && b == 1) g.useItem();
  }
  else if (op == "rot") { float y = 0, p = 0; in >> y >> p; g.setRotation(y, p, true); }
  else if (op == "also") { // a second module next to the one under test: also <id> [<setting>=<value> ...]
    std::string id, kv; in >> id;
    if (Module* m = client().mm().byId(id.c_str())) {
      while (in >> kv) {
        size_t q = kv.find('=');
        if (Setting* s = m->find((id + "-" + kv.substr(0, q)).c_str())) applyText(*s, kv.substr(q + 1));
        else dlogf("CASE %s | no setting %s", id.c_str(), kv.c_str());
      }
      m->setEnabled(true);
    }
  }
  else if (op == "shot") { std::string f; in >> f; (void)!std::system(("import -window root " + f).c_str()); }
  else if (op == "turn") { // mouse movement, as the game delivers it
    float x = 0, y = 0; in >> x >> y;
    JNIEnv* e = jvm::env;
    jobject pl = mc::player();
    e->CallVoidMethod(pl, e->GetMethodID(e->GetObjectClass(pl), "method_5872", "(DD)V"), (jdouble)x, (jdouble)y);
  }
  else if (op == "log") {
    std::string feet = g.blockNameAt(client().snap().self.pos), al;
    for (int i = 0; i < 9; i++) { auto& it = client().snap().self.hotbar[i]; if (!it.empty) feet += " " + std::to_string(i) + ":" + it.itemName + "x" + std::to_string(it.count); }
    for (auto& a : client().aliases) al += " " + a.first + "->" + a.second;
    dlogf("LOG %s | %s | feet=%s |%s", g_case.c_str(), scene().c_str(), feet.c_str(), al.c_str());
  }
  else if (op == "inv") {
    const GameSnapshot& s = client().snap();
    std::string rest; std::getline(in >> std::ws, rest);
    std::string o = rest + " | slot" + n(s.self.hotbarIndex) + " hot";
    auto put = [&](const ItemStackInfo* p, int c) { for (int i = 0; i < c; i++) if (!p[i].empty) o += " " + n(i) + ":" + p[i].itemName + "x" + n(p[i].count); };
    put(s.self.hotbar, 9); o += " main"; put(s.self.mainInv, 27);
    o += " off=" + s.self.offhand.itemName + " armor=" + n(s.self.armor);
    if (s.onScreen) { o += " SCREEN" + n(s.openContainerSize); int c = std::max(0, s.openContainerSize - 36); put(s.containerSlots.data(), std::min<int>(c, (int)s.containerSlots.size())); }
    o += " vel " + n(s.self.velocity.x) + "/" + n(s.self.velocity.y) + "/" + n(s.self.velocity.z) + (s.self.onGround ? " ground" : " air") + (s.self.sprinting ? " sprint" : "") + (s.self.sneaking ? " sneak" : "") + (s.self.usingItem ? " using" : "") + " hp" + n(s.self.health);
    for (size_t i = s.chat.size() > 2 ? s.chat.size() - 2 : 0; i < s.chat.size(); i++) o += " <" + s.chat[i].text + ">";
    dlogf("LOG %s", o.c_str());
  }
  else if (op == "open") {
    JNIEnv* e = jvm::env;
    auto load = [&](const char* n) { return (jclass)e->CallObjectMethod(jvm::gClassLoader, jvm::gLoadClass, e->NewStringUTF(n)); };
    jclass inv = load("net.minecraft.class_490"), m = load("net.minecraft.class_310");
    jobject scr = e->NewObject(inv, e->GetMethodID(inv, "<init>", "(Lnet/minecraft/class_1657;)V"), mc::player());
    e->CallVoidMethod(mc::mc(), e->GetMethodID(m, "method_1507", "(Lnet/minecraft/class_437;)V"), scr);
  }
  else if (op == "macros") { std::string j; std::getline(in, j); client().macros.load(nlohmann::json::parse(j)); }
  else if (op == "block") { // block x1 y1 z1 [x2 y2 z2]: every non-air block in the box
    int a[6]; int n = 0; while (n < 6 && in >> a[n]) n++; if (n == 3) for (int i = 0; i < 3; i++) a[3 + i] = a[i];
    std::string o;
    for (int y = a[1]; y <= a[4]; y++) for (int x = a[0]; x <= a[3]; x++) for (int z = a[2]; z <= a[5]; z++) {
      Vec3 p(x + .5f, y + .5f, z + .5f); std::string b = g.blockNameAt(p);
      if (!b.empty()) { o += " " + std::to_string(x) + "/" + std::to_string(y) + "/" + std::to_string(z) + "=" + b; if (b == "respawn_anchor") o += "#" + std::to_string(g.anchorChargeAt(p)); }
    }
    dlogf("LOG %s BLOCKS +%d%s", g_case.c_str(), (int)(nowMs() - g_t0), o.c_str());
  }
  else if (op == "ents") {
    std::string o; for (auto& e : client().snap().entities) o += " " + e.typeName + "@" + n(e.pos.x) + "/" + n(e.pos.y) + "/" + n(e.pos.z) + (e.kind == EntKind::Player ? "hp" + n(e.health) + (e.blocking ? "B" : "") : "");
    dlogf("LOG %s ENTS +%d%s | hp%.1f held%d rot%.1f/%.1f%s y%.2f v%.2f/%.2f/%.2f", g_case.c_str(), (int)(nowMs() - g_t0), o.c_str(), client().snap().self.health, client().snap().self.hotbarIndex, client().snap().self.yaw, client().snap().self.pitch, client().snap().self.usingItem ? " USING" : "", client().snap().self.pos.y, client().snap().self.velocity.x, client().snap().self.velocity.y, client().snap().self.velocity.z);
  }
  else if (op == "set") { std::string id, kv; in >> id; if (Module* m = client().mm().byId(id.c_str())) while (in >> kv) { size_t q = kv.find('='); if (Setting* s = m->find((id + "-" + kv.substr(0, q)).c_str())) applyText(*s, kv.substr(q + 1)); } }
  else if (op == "on" || op == "off") { std::string id; in >> id; if (Module* m = client().mm().byId(id.c_str())) client().setModuleEnabled(m, op == "on"); }
  else if (op == "menu") { int on = 0; in >> on; client().setMenuOpen(on != 0); }
  else if (op == "all") { int on = 0; in >> on; for (auto& m : client().mm().modules) m->setEnabled(on != 0); }
  else if (op == "perf") {
    std::ifstream f("/proc/self/statm");
    long size = 0, rss = 0; f >> size >> rss;
    int on = 0;
    for (auto& m : client().mm().modules) on += m->enabled.load();
    dlogf("LOG perf %d fps | %ld MB | %d modules on | menu %d | %s", client().fps, rss * 4 / 1024, on, (int)client().menuOpen.load(), scene().substr(0, 60).c_str());
  }
  else if (op == "sh") { std::string c; std::getline(in, c); (void)!std::system(("(" + c + ") >/dev/null 2>&1 &").c_str()); }
  else if (op == "tour") {
    std::string dir; size_t a = 0, b = 0; in >> dir >> a >> b;
    std::vector<std::string> steps;
    auto& mods = client().mm().modules;
    for (size_t i = a; i < b && i < mods.size(); i++) {
      steps.push_back("tourpick " + mods[i]->id);
      for (int y = 0; y < 6; y++) steps.push_back("tourshot " + dir + "/" + std::to_string(1000 + i) + "_" + std::to_string(y) + "_" + mods[i]->id + ".png " + std::to_string(y * 380));
    }
    g_lines.insert(g_lines.begin() + (long)g_at, steps.begin(), steps.end());
  }
  else if (op == "tourpick") { std::string id; in >> id; internal::menu::debugSelect(id); g_until = nowMs() + 220; }
  else if (op == "tourshot") { // the picture shows the frame before, so scroll now and shoot at the next step
    static float at = 0.f;
    std::string f; float y = 0; in >> f >> y;
    const float max = internal::menu::debugScroll(y);
    if (y > 0.f && y - max >= 380.f) return;
    if (y != at && y > 0.f) { at = y; g_at--; g_until = nowMs() + 150; return; }
    at = 0.f;
    (void)!std::system(("import -window root -crop 360x680+810+20 " + f).c_str());
  }
  else if (op == "rescan") finderRescan();
  else if (op == "finds") { std::string t; in >> t; dlogf("FINDS %s %d fps %s", t.c_str(), client().fps, finderReport().c_str()); }
  else if (op == "slot") { int s = 0; in >> s; g.setHotbar(s); }
  else if (op == "begin") {
    allOff();
    in >> g_case;
    Module* m = client().mm().byId(g_case.c_str());
    if (!m) { dlogf("CASE %s | missing", g_case.c_str()); return; }
    std::string kv;
    while (in >> kv) {
      size_t q = kv.find('=');
      std::string k = kv.substr(0, q), v = kv.substr(q + 1);
      for (char& c : v) if (c == '_') c = ' ';
      Setting* s = m->find(k.c_str());
      if (!s) s = m->find((g_case + "-" + k).c_str());
      if (s) applyText(*s, v); else dlogf("CASE %s | no setting %s", g_case.c_str(), k.c_str());
    }
    g_actions.clear(); g_last.clear(); g_draws = 0; g_tl.clear(); g_t0 = nowMs();
    client().notifications.clear();
    m->setEnabled(true);
    g_running = true;
    g_begin = scene();
  }
  else if (op == "end") {
    g_running = false;
    if (client().snap().onScreen) g.closeScreen();
    std::string out;
    for (auto& a : g_actions) {
      out += " " + a.first + "=" + std::to_string(a.second);
      if (g_last.count(a.first)) out += "(" + g_last[a.first] + ")";
    }
    std::string toast;
    for (auto& t : client().notifications) toast += " [" + t.text + "]";
    const GameSnapshot& s = client().snap();
    dlogf("CASE %s |%s | draw=%d |%s | hp=%.1f held=%s off=%s | %s -> %s", g_case.c_str(), out.c_str(), g_draws, toast.c_str(),
          s.self.health, s.self.heldName.c_str(), s.self.offhand.itemName.c_str(), g_begin.c_str(), scene().c_str());
    dlogf("LOG TL%s on=%d", g_tl.substr(0, 900).c_str(), (int)client().mm().isModuleEnabled(g_case.c_str()));
    if (int f = client().renderFlags()) dlogf("FLAGS %s %d", g_case.c_str(), f);
    allOff();
  }
}
} // namespace

InternalGame& game() { static TraceGame g; return g; }

void step() {
  if (!g_loaded) {
    g_loaded = true;
    if (const char* p = std::getenv("GRINCH_TEST_SCRIPT")) {
      std::ifstream f(p);
      for (std::string l; std::getline(f, l);) if (!l.empty() && l[0] != '#') g_lines.push_back(l);
    }
    for (auto& m : client().mm().modules) g_defaults[m->id] = m->settings;
  }
  if (!client().inGame() || nowMs() < g_until) return;
  while (g_at < g_lines.size() && nowMs() >= g_until) {
    { const std::string l = g_lines[g_at++]; run(l); } // a copy: tour adds lines
    if (g_at == g_lines.size()) dlogf("SCRIPT DONE");
  }
}

void countDraws(DrawList& dl) {
  if (!g_running) return;
  auto wrap = [](auto& f) { f = [g = f](auto&&... a) { g_draws++; g(a...); }; };
  wrap(dl.line); wrap(dl.triangleFilled); wrap(dl.rectFilled); wrap(dl.rectOutline);
  wrap(dl.circle); wrap(dl.circleFilled); wrap(dl.text); wrap(dl.bezier);
}
} // namespace grinch::trace
#endif
