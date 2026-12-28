// GRINCH Client implementation (see core/client.h).
#include "core/client.h"
#include "modules/managers.h"
#include <mutex>

namespace grinch {

Client& Client::get() {
  static Client c;
  return c;
}

// ---------------------------------------------------------------- friends (core-owned)
FriendList friends;
void FriendList::load() {
  std::string data = readFile(dataDir() / "friends.txt");
  for (auto& line : split(data, '\n')) {
    std::string t = trim(line);
    if (!t.empty()) add(t); // each name once
  }
}
void FriendList::save() const {
  std::string data;
  for (auto& n : names) data += n + "\n";
  writeFile(dataDir() / "friends.txt", data);
}

// ---------------------------------------------------------------- config files
static fs::path configsDir() {
  fs::path d = dataDir() / "configs";
  std::error_code ec;
  fs::create_directories(d, ec);
  return d;
}

// Obfuscation (not crypto): XOR stream keyed by the config name so every file differs.
static void obfuscate(std::string& data, const std::string& name) {
  uint64_t seed = 0x9E3779B97F4A7C15ull ^ 0xD21AC0FFEE12D00Dull;
  for (char c : name) seed = seed * 31ull + (uint8_t)c;
  Rng r(seed);
  for (size_t i = 0; i < data.size(); i++) data[i] = (char)((uint8_t)data[i] ^ (uint8_t)(r.next() >> 33));
}

// A profile is called what its file is called: the name also is the key to read it.
std::string Client::configName(const std::string& typed) {
  std::string out;
  for (char c : typed) if ((unsigned char)c >= 0x80 || std::isalnum((unsigned char)c) || c == ' ' || c == '_' || c == '-') out += c;
  if (out.size() > 60) {
    size_t n = 60;
    while (n && ((unsigned char)out[n] & 0xC0) == 0x80) n--; // no half characters
    out.resize(n);
  }
  return trim(out);
}
static std::string safeName(const std::string& n) {
  const std::string out = Client::configName(n);
  return out.empty() ? "default" : out;
}

static nlohmann::json settingValueJson(const Setting& s) {
  switch (s.type) {
    case SettingType::Bool: return s.b;
    case SettingType::Float: return s.f;
    case SettingType::Enum: return s.i;
    case SettingType::Key: return s.key;
    case SettingType::Color: return s.color;
    case SettingType::Str: return s.s;
  }
  return nullptr;
}
static int number(const nlohmann::json& v, int lo, int hi) { return (int)std::clamp(v.get<double>(), (double)lo, (double)hi); }
static void applySettingValue(Setting& s, const nlohmann::json& v) { // nothing the menu could not set
  switch (s.type) {
    case SettingType::Bool: if (v.is_boolean()) s.b = v.get<bool>(); break;
    case SettingType::Float: if (v.is_number()) s.f = std::clamp(v.get<float>(), s.min, s.max); break;
    case SettingType::Enum: if (v.is_number() && !s.options.empty()) s.i = number(v, 0, (int)s.options.size() - 1); break;
    case SettingType::Key: if (v.is_number()) s.key = number(v, 0, 511); break;
    case SettingType::Color: if (v.is_number()) s.color = v.get<uint32_t>(); break;
    case SettingType::Str: if (v.is_string()) s.s = v.get<std::string>(); break;
  }
}

// ---------------------------------------------------------------- lifecycle
bool Client::init(Game* game) {
  if (inited) return true;
  game_ = game;
  renderThreadId = std::this_thread::get_id();
  register_builtin_modules(mm_);
  register_port_modules(mm_);
  register_activity_modules(mm_);
  register_finder_modules(mm_);
  for (auto& m : mm_.modules) defaults_.push_back(m->settings);
  friends.load();
  loadConfig("default");
  currentConfig = "default";
  inited = true;
  dlogf("client: %zu modules registered", mm_.modules.size());
  return true;
}

void Client::shutdown() {
  if (!inited) return;
  saveConfig(currentConfig);
  for (auto& m : mm_.modules)
    if (m->enabled) m->setEnabled(false);
  if (Game* activeGame = game()) activeGame->updateJump(UINT64_MAX, keyDown(keys::K_SPACE));
  friends.save();
  inited = false;
}

void Client::setWorldModulesAvailable(bool available) {
  if (worldModulesAvailable_ == available) return;
  worldModulesAvailable_ = available;
  if (!available) {
    snap_ = {};
    manualClick_.store(false);
  }
}

// ---------------------------------------------------------------- input
void Client::handleKey(int glfwKey, bool down, bool gameInput) {
  if (glfwKey <= 0 || glfwKey >= 512) return;
  bool was = keys_[glfwKey];
  keys_[glfwKey] = down;
  if (!down || was) return; // only fresh presses below
  lastKey.store(glfwKey);   // bind-capture reads this even while the menu is open
  keySeq.fetch_add(1);

  const bool typed = menuTyping.load() && glfwKey < keys::K_ESCAPE && !keys::isMouse(glfwKey); // a letter for a text field of the menu
  // While chat, an inventory or any other screen is open every key belongs to it.
  if (screenOpen.load() && !menuOpen.load()) return;

  if (glfwKey == menuKey && !typed) {
    toggleMenu();
    return;
  }
  // no bind toggles for keystrokes aimed at the menu (search box, bind picker):
  // the input hook sets gameInput=false for those. In External mode this is the
  // game-focused test, so binds fire while playing even with the menu window up.
  if (!gameInput) return;

  macros.pressed(glfwKey);
  // module hotkeys (bindKey set via the menu)
  for (auto& m : mm_.modules)
    if (m->bindKey == glfwKey && m->bindKey) setModuleEnabled(m.get(), !m->enabled.load());
}

bool Client::handleMouseButton(int button, bool down) {
  if (button >= 0 && button < 3) mouse_[button].store(down);
  // The external input hook forwards clicks while Minecraft has focus, even
  // when the desktop menu is open.
  if (gameplayPaused() || !inited) return true;
  // your own left click counts as an attack for every module (reference: the
  // attack event fires for manual hits too): Shield Breaker On Hit, Re-Mace, combo
  // tracking. Resolved on the render thread (this can be the input hook thread).
  swallowNextClick.store(false);
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  for (auto& m : mm_.modules)
    if (m->behavior) { bh::invq::setActiveModule(m.get()); m->behavior->onMouseButton(*m, button, down, snap_); }
  bh::invq::setActiveModule(nullptr);
  if (button == 0 && down && !snap_.onScreen && !swallowNextClick.load()) manualClick_.store(true); // a swallowed click never reaches the game: no hit of yours
  // A behavior called swallowClick() while handling this event: drop it from the game.
  return !swallowNextClick.load();
}

int Client::renderFlags() {
  if (inGame() && !worldModulesAvailable_) return 0;
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  int f = 0;
  if (const Module* r = mm_.byId("render-optimizer"); r && r->enabled.load()) {
    static const std::pair<const char*, int> opts[] = {
      {"render-optimizer-hurt-cam", NoHurtCam}, {"render-optimizer-fire", NoFire}, {"render-optimizer-particles", NoParticles},
      {"render-optimizer-background-tint", NoBackgroundTint}, {"render-optimizer-shorten-loading-screen", ShortLoading},
      {"render-optimizer-no-scoreboard", NoScoreboard}, {"render-optimizer-no-title", NoTitle}, {"render-optimizer-no-hotbar-text", NoHotbarText}};
    for (auto& o : opts) if (r->bval(o.first)) f |= o.second;
  }
  if (mm_.isModuleEnabled("no-bounce")) f |= NoItemBounce;
  if (mm_.isModuleEnabled("anti-resource-pack")) f |= NoServerPack;
  return f;
}

std::array<int, 6> Client::ambience() {
  std::array<int, 6> a{};
  if (inGame() && !worldModulesAvailable_) return a;
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  const Module* m = mm_.byId("ambience");
  if (!m || !m->enabled.load()) return a;
  const bool fog = m->bval("ambience-fog");
  a[0] = (fog ? 1 : 0) | (m->bval("ambience-sky") ? 2 : 0) | (m->bval("ambience-custom-time") ? 4 : 0) |
         (fog && m->bval("ambience-cover-horizon-band") ? 8 : 0);
  a[2] = std::max(4, (int)m->fval("ambience-end"));
  a[1] = std::min((int)m->fval("ambience-start"), a[2] - 1); // never a hard wall
  a[3] = (int)m->cval("ambience-color");
  a[4] = (int)m->cval("ambience-sky-color");
  a[5] = (int)m->fval("ambience-time") % 24000;
  return a;
}

// Whole names only: "Bob" stays untouched inside "Bobby". Same rule as GrinchClient.mask.
std::string Client::masked(std::string text) const {
  auto part = [](char c) { return c == '_' || std::isalnum((unsigned char)c); };
  for (auto& a : aliases) {
    if (a.first.empty()) continue;
    for (size_t at = text.find(a.first); at != std::string::npos; ) {
      size_t end = at + a.first.size();
      if ((at > 0 && part(text[at - 1])) || (end < text.size() && part(text[end]))) { at = text.find(a.first, end); continue; }
      text.replace(at, a.first.size(), a.second);
      at = text.find(a.first, at + a.second.size());
    }
  }
  return text;
}

// ---------------------------------------------------------------- module control
// A module that cannot do anything yet because a key is not set says so when it is switched on.
static const char* missingKey(const Module& m) {
  auto none = [&](std::initializer_list<const char*> keys) { for (auto k : keys) if (m.kval(k)) return false; return true; };
  if (m.id == "block-in" && none({"block-in-key"})) return "Key";
  if (m.id == "instant-shield" && none({"instant-shield-swap-key"})) return "Swap Key";
  if (m.id == "freelook" && none({"freelook-key"})) return "Key";
  if (m.id == "auto-soup" && m.enumVal("auto-soup-mode") == "Manual" && none({"auto-soup-key"})) return "Key";
  if (m.id == "refill" && !m.bval("refill-auto-refill") && none({"refill-refill-key"})) return "Refill key";
  if (m.id == "cart-refill" && m.enumVal("cart-refill-mode") == "Keybind" && none({"cart-refill-refill-key"})) return "Refill Key";
  if (m.id == "insta-cart" && none({"insta-cart-trigger-key"})) return "Trigger Key";
  if (m.id == "macros" && none({"macros-projectile", "macros-pearl", "macros-golden-head", "macros-golden-apple", "macros-health-potion"})) return "Pearl";
  return nullptr;
}
void Client::setModuleEnabled(Module* m, bool on) {
  if (!m || m->enabled.load() == on) return;
  if (on && !worldModulesAvailable_ && m->id != "hud") {
    notify(m->name + " is not available here", theme::ORANGE);
    return;
  }
  if (inited && std::this_thread::get_id() != renderThreadId) {
    // called from the menu thread -> run on the render thread so behaviors see valid JNI state
    std::string id = m->id;
    if (game_) {
      game_->executeOnGameThread([id, on] { client().setModuleEnabled(client().mm().byId(id.c_str()), on); });
      return;
    }
  }
  m->setEnabled(on); // fires behavior onEnable/onDisable
  if (on)
    if (const char* key = missingKey(*m)) notify(m->name + ": set \"" + key + "\" in its settings first", theme::ORANGE, 6.f);
  notify(m->name + (on ? " enabled" : " disabled"), on ? theme::accent() : 0xFF777777u, 2.f);
  scheduleSave();
}

void Client::notify(const std::string& text, uint32_t color, float life) {
  notifications.push_back({text, color, nowMs(), life});
  if (notifications.size() > 10) notifications.pop_front();
}

// ---------------------------------------------------------------- frame pipeline
void Client::applyThemeColor() {
  if (Module* o = mm_.byId("options")) { theme::setClientHue(o->fval("options-gui-client-hue")); theme::setHue(o->fval("options-gui-hue")); theme::setTone(o->fval("options-gui-tone")); }
}

void Client::frame(DrawList& dl, int /*displayWidth*/, int /*displayHeight*/) {
  if (!inited) return;
  applyThemeColor();

  // fps (EMA over frame intervals)
  const uint64_t now = nowUs();
  if (lastFrameUs && now > lastFrameUs) {
    double inst = 1e6 / (double)(now - lastFrameUs);
    fpsEma = fpsEma < 1.0 ? inst : fpsEma * 0.9 + inst * 0.1;
  }
  lastFrameUs = now;
  fps = (int)(fpsEma + 0.5);
  frameCount++;

  // snapshot (mode-provided builder)
  snap_.time = nowMs();
  snap_.fps = fps;
  if (snapProvider && worldModulesAvailable_) snapProvider(snap_);

  // a screen of the game always wins over the menu (death screen, server GUI, ...)
  if (menuGatesGameplay.load()) {
    screenOpen.store(snap_.inGame && snap_.onScreen);
    if (screenOpen.load()) setMenuOpen(false);
  }

  // menu open/close transitions
  bool menu = menuOpen.load();
  if (menu != menuWasOpen) {
    menuWasOpen = menu;
    if (onMenuToggled) onMenuToggled(menu);
  }

  // prune notifications
  uint64_t t = nowMs();
  while (!notifications.empty() && (double)(t - notifications.front().born) > notifications.front().life * 1000.0)
    notifications.pop_front();

  // debounced config save
  if (saveDirty && t >= saveAtMs) {
    saveDirty = false;
    saveConfig(currentConfig);
  }

  if (sendKey)
    macros.frame(nowMs(), !worldModulesAvailable_ || !snap_.inGame || snap_.onScreen || menuOpen.load(), snap_.self,
                 [this](int k) { return k >= keys::K_MOUSE_LEFT && k <= keys::K_MOUSE_MIDDLE ? mouseDown(k - keys::K_MOUSE_LEFT) : keyDown(k); }, sendKey);

  aliases.clear(); // Streamer Mode and Name Hider fill it again below

  // World modules locked: only the cosmetic HUD draws, nothing reads or touches the world.
  if (!worldModulesAvailable_) {
    std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
    Module* hud = mm_.byId("hud");
    if (hud && hud->behavior) hud->behavior->draw2D(*hud, snap_, dl);
    bh::drawNotifications(snap_, dl, 1.f);
    return;
  }

  // ---- behaviors ----
  {
    std::lock_guard<std::recursive_mutex> lk(mm_.mtx);

    game_->updateJump(nowMs(), keyDown(keys::K_SPACE));

    // managers (see modules/managers.h): shared target/attacker bookkeeping and
    // lapsed hotbar-hold reverts run before the behaviors that consult them.
    if (manualClick_.exchange(false)) // a manual hit on whatever the crosshair holds
      if (uint64_t h = game_->crosshairEntity()) bh::registerAttack(h);
    bh::tgt::beginFrame(snap_);
    bh::atk::trackShields(snap_);
    bh::pops::track(snap_);
    bh::invq::housekeep(*game_, snap_);

    // frame pass: every frame, all modules (behaviors gate on m.enabled themselves)
    // (each call is tagged with its module so the hotbar manager knows who asks)
    for (auto& m : mm_.modules)
      if (m->behavior) { bh::invq::setActiveModule(m.get()); m->behavior->frame(*m, *game_, snap_); }

    // tick pass: ~20 Hz, enabled modules only
    if (now - lastTickUs >= 50000ull) {
      lastTickUs = now;
      bh::clickq::tick(*game_, snap_); // queued inventory clicks (reference PacketQueue)
      for (auto& m : mm_.modules)
        if (m->behavior && m->enabled.load()) { bh::invq::setActiveModule(m.get()); m->behavior->tick(*m, *game_, snap_); }
    }
    bh::invq::setActiveModule(nullptr);

    if (!aliases.empty()) { // our own overlays must not show what the game hides
      for (DrawList* d : { &dl, front }) {
        if (!d) continue;
        d->text = [this, t = d->text](Vec2 p, const std::string& s, uint32_t c, float z) { t(p, masked(s), c, z); };
        d->textSize = [this, t = d->textSize](const std::string& s, float z) { return t(masked(s), z); };
      }
    }
    for (auto& m : mm_.modules)
      if (m->behavior) m->behavior->draw2D(*m, snap_, dl);
    // toasts show even with the HUD off; an enabled HUD can hide them and scales them
    Module* hud = mm_.byId("hud");
    bool hudOn = hud && hud->enabled.load();
    if (!hudOn || hud->bval("hud-notifications"))
      bh::drawNotifications(snap_, dl, hudOn ? hud->fval("hud-scale") : 1.f);

    // rotation manager: the single setRotation of the frame when any module
    // submitted a desired rotation (highest priority, last submission wins ties)
    bh::rot::apply(*game_, snap_);
  }
}

// ---------------------------------------------------------------- configs
void Client::scheduleSave() {
  saveDirty = true;
  saveAtMs = nowMs() + 2000; // 2s debounce
}

bool Client::saveConfig(const std::string& name) {
  nlohmann::json j;
  j["menuKey"] = menuKey;
  j["ui"] = 5;
  j["macros"] = macros.save();
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  nlohmann::json jm = nlohmann::json::object();
  for (auto& m : mm_.modules) {
    nlohmann::json e;
    e["on"] = m->enabled.load();
    if (m->bindKey) e["bind"] = m->bindKey;
    if (m->favorite) e["fav"] = true;
    if (m->hudX >= 0.f) { e["hx"] = m->hudX; e["hy"] = m->hudY; }
    if (!m->hudPinned) e["pin"] = false;
    nlohmann::json js = nlohmann::json::object();
    for (auto& s : m->settings) js[s.id] = settingValueJson(s);
    e["s"] = std::move(js);
    jm[m->id] = std::move(e);
  }
  j["modules"] = std::move(jm);
  std::string data = j.dump();
  obfuscate(data, safeName(name));
  return writeFile(configsDir() / (safeName(name) + ".cfg"), data);
}

static bool readConfig(const std::string& name, nlohmann::json& j) {
  std::string data = readFile(configsDir() / (safeName(name) + ".cfg"));
  if (data.empty()) return false;
  obfuscate(data, safeName(name));
  try {
    j = nlohmann::json::parse(data);
  } catch (...) {
    // keep the file: the next save would replace it with the defaults
    const fs::path file = configsDir() / (safeName(name) + ".cfg");
    std::error_code ec;
    fs::copy_file(file, file.string() + ".broken", fs::copy_options::overwrite_existing, ec);
    dlogf("config '%s' is damaged, kept as %s.cfg.broken", name.c_str(), safeName(name).c_str());
    return false;
  }
  return j.is_object();
}

bool Client::switchConfig(const std::string& name) {
  if (saveDirty) { saveDirty = false; saveConfig(currentConfig); } // the last changes belong to the old one
  nlohmann::json j;
  if (!readConfig(name, j)) return false;
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  for (size_t i = 0; i < mm_.modules.size(); i++) {
    Module& m = *mm_.modules[i];
    if (m.enabled.load()) m.setEnabled(false);
    m.settings = defaults_[i]; // for what the file does not know yet
    m.bindKey = 0; m.favorite = false; m.hudX = m.hudY = -1.f; m.hudPinned = true;
  }
  applyConfig(j);
  currentConfig = safeName(name);
  return true;
}

bool Client::loadConfig(const std::string& name) {
  nlohmann::json j;
  return readConfig(name, j) && applyConfig(j);
}

bool Client::applyConfig(const nlohmann::json& j) {
  std::lock_guard<std::recursive_mutex> lk(mm_.mtx);
  if (j.contains("menuKey") && j["menuKey"].is_number())
    if (const int k = number(j["menuKey"], 0, 512); k >= keys::K_SPACE && k < 512 && k != keys::K_ESCAPE) menuKey = k; // or nothing opens the menu
  macros.load(j.contains("macros") ? j["macros"] : nlohmann::json());
  if (!j.contains("modules") || !j["modules"].is_object()) return false;
  for (auto& [id, e] : j["modules"].items()) {
    Module* m = mm_.byId(id.c_str());
    if (!m || !e.is_object()) continue;
    m->bindKey = e.contains("bind") && e["bind"].is_number() ? number(e["bind"], 0, 511) : 0;
    m->favorite = e.contains("fav") && e["fav"].is_boolean() && e["fav"].get<bool>();
    bool placed = e.contains("hx") && e["hx"].is_number() && e.contains("hy") && e["hy"].is_number();
    m->hudX = placed ? e["hx"].get<float>() : -1.f;
    m->hudY = placed ? e["hy"].get<float>() : -1.f;
    m->hudPinned = !(e.contains("pin") && e["pin"].is_boolean()) || e["pin"].get<bool>();
    if (e.contains("s") && e["s"].is_object())
      for (auto& [sid, v] : e["s"].items())
        if (Setting* s = m->find(sid.c_str())) applySettingValue(*s, v);
    if (e.contains("on") && e["on"].is_boolean() && e["on"].get<bool>()) m->setEnabled(true);
  }
  // 0.18: these modules did nothing with their old defaults. Values you changed stay.
  if (!j.contains("ui") || !j["ui"].is_number() || j["ui"].get<int>() < 3) {
    auto old = [&](const char* mod, const char* id, bool offOnly = false) -> Setting* {
      Module* m = mm_.byId(mod);
      return m && !(offOnly && m->enabled.load()) ? m->find(id) : nullptr;
    };
    for (auto& p : std::initializer_list<std::pair<const char*, const char*>>{
           {"target-indicator", "target-indicator-show-indicator"}, {"auto-item", "auto-item-auto-tool"}, {"auto-item", "auto-item-auto-sword"},
           {"friends", "friends-middle-click-friends"}, {"render-optimizer", "render-optimizer-hurt-cam"},
           {"render-optimizer", "render-optimizer-fire"}, {"refill", "refill-auto-refill"}})
      if (Setting* s = old(p.first, p.second)) s->b = true;
    // speed changes never start by themselves: only while the module is off
    if (Setting* s = old("timer", "timer-speed", true); s && s->f == 1.f) s->f = 1.2f;
    if (Setting* s = old("fast-break", "fast-break-multiplier", true); s && s->f == 1.f) s->f = 1.3f;
    if (Setting* s = old("freelook", "freelook-key"); s && !s->key) s->key = 342; // left Alt
    if (Setting* s = old("teams", "teams-team-mode"); s && s->i == 0) s->i = 1; // Color
  }
  // 0.21: the default color got paler; a color you picked stays
  if (j.contains("ui") && j["ui"].is_number() && j["ui"].get<int>() < 4)
    if (Module* o = mm_.byId("options"))
      if (Setting* hue = o->find("options-gui-hue"); hue && hue->f == 87.f) hue->f = theme::kDefaultHue;
  // 0.22: Auto Mace waited for a 10 block fall and kept the mace out. Only untouched settings move.
  if (!j.contains("ui") || !j["ui"].is_number() || j["ui"].get<int>() < 5)
    if (Module* m = mm_.byId("auto-mace")) {
      Setting *fall = m->find("auto-mace-min-fall-distance"), *best = m->find("auto-mace-breach-check"), *back = m->find("auto-mace-swap-back");
      if (fall && best && back && fall->f == 10.f && !best->b && !back->b) { fall->f = 3.f; best->b = back->b = true; }
    }
  // 0.22: a softer default fog than plain white
  if (!j.contains("ui") || !j["ui"].is_number() || j["ui"].get<int>() < 5)
    if (Module* m = mm_.byId("ambience"))
      if (Setting* c = m->find("ambience-color"); c && c->color == 0xFFFFFFFFu) c->color = 0xFFD3E2F2u;
  // profiles from before the redesign: move untouched defaults to the new look
  if (!j.contains("ui"))
    if (Module* o = mm_.byId("options")) {
      if (Setting* hue = o->find("options-gui-hue"); hue && hue->f == 292.f) hue->f = theme::kDefaultHue;
      if (Setting* bg = o->find("options-menu-background"); bg && bg->i == 0) bg->i = 1;
    }
  return true;
}

bool Client::deleteConfig(const std::string& name) {
  std::error_code ec;
  return fs::remove(configsDir() / (safeName(name) + ".cfg"), ec); // remove() returns bool here
}

std::vector<std::string> Client::listConfigs() {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto& entry : fs::directory_iterator(configsDir(), ec)) {
    if (!entry.is_regular_file()) continue;
    std::string f = entry.path().filename().string();
    if (f.size() > 4 && f.substr(f.size() - 4) == ".cfg")
      out.push_back(f.substr(0, f.size() - 4));
  }
  std::sort(out.begin(), out.end());
  return out;
}

} // namespace grinch
