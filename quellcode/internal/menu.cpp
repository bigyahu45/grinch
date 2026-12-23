// In-game menu: navigation, module list and settings in one window, plus the HUD layout editor.
// Rendered between ImGui::NewFrame() and ImGui::Render(); the backdrop behind it is drawn
// by gl_hook before the ImGui draw data, keyed on menu::backdropAlpha().
#include "internal/internal.h"
#include "core/branding.h"
#include "core/client.h"
#include "core/keys.h"
#include "core/theme.h"
#include "core/theme_ui.h"
#include "imgui.h"
#include "imgui_internal.h" // TempInputIsActive: the slider's Ctrl+click text entry
#include "misc/cpp/imgui_stdlib.h" // InputText over std::string (Setting::s)
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace grinch::internal::menu {

static float g_anim = 0;                    // 0 = closed, 1 = open (eased)
static std::map<std::string, float> g_knob; // switch animation per control id
static std::string g_captureTarget;         // capture id currently listening for a key
static uint64_t g_captureSeq = 0;
static ImFont* g_fMain = nullptr;
static ImFont* g_fStrong = nullptr;
static ImFont* g_fSmall = nullptr;
static ImFont* g_fTitle = nullptr;
static ImFont* g_fKey = nullptr;

float backdropAlpha() { return g_anim; }

// ---------------------------------------------------------------- palette (0xAARRGGBB)
static uint32_t kInk, kRail, kRaised, kLine, kHover, kHot, kOff; // tinted with the accent, see applyColors()
static constexpr uint32_t kText = theme::TEXT, kDim = theme::TEXT_DIM, kFaint = theme::TEXT_FAINT;
static uint32_t kAccent;

static constexpr float kPad = 24.f, kRound = 6.f, kWinRound = 10.f, kSetRow = 36.f;

// ---------------------------------------------------------------- helpers
static ImVec4 cv(uint32_t c) { return ImVec4(theme::r(c), theme::g(c), theme::b(c), theme::a(c)); }
// through the style, so everything drawn by hand fades with the menu too
static ImU32 imc(uint32_t c) { return ImGui::GetColorU32(cv(c)); }

static uint32_t mix(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int s = 0; s < 32; s += 8) {
    float x = (float)((a >> s) & 0xFF), y = (float)((b >> s) & 0xFF);
    out |= (uint32_t)(x + (y - x) * t) << s;
  }
  return out;
}

static void text(ImDrawList* dl, ImFont* f, ImVec2 p, uint32_t col, const char* s) {
  dl->AddText(f, f->FontSize, { std::floor(p.x), std::floor(p.y) }, imc(col), s);
}
static float textW(ImFont* f, const char* s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, -1.f, s).x; }
static float midY(ImFont* f, float y, float h) { return y + (h - f->FontSize) * 0.5f; }

// Shortened with an ellipsis to fit; `cut` says it was.
static std::string fit(ImFont* f, const std::string& s, float maxW, bool* cut = nullptr) {
  if (cut) *cut = false;
  if (textW(f, s.c_str()) <= maxW) return s;
  if (cut) *cut = true;
  std::string r = s;
  while (!r.empty() && textW(f, (r + "\u2026").c_str()) > maxW) {
    while (r.size() > 1 && (r.back() & 0xC0) == 0x80) r.pop_back();
    r.pop_back();
  }
  while (!r.empty() && r.back() == ' ') r.pop_back();
  return r + "\u2026";
}

static float paragraph(ImDrawList* dl, ImFont* f, ImVec2 p, float w, uint32_t col, const std::string& s) {
  dl->AddText(f, f->FontSize, p, imc(col), s.c_str(), nullptr, w);
  return f->CalcTextSizeA(f->FontSize, FLT_MAX, w, s.c_str()).y;
}

// A row reserves its own space, whatever was placed inside it by hand.
static void rowEnd(ImVec2 p, float w, float h) {
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy({ w, h });
}

static void tooltip(const char* s) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 10.f, 8.f });
  ImGui::PushFont(g_fSmall);
  if (ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(300.f);
    ImGui::TextUnformatted(s);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
  ImGui::PopFont();
  ImGui::PopStyleVar();
}
static bool hoverDelay() { return ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay); }

static void line(ImDrawList* dl, ImVec2 a, ImVec2 b) { dl->AddLine(a, b, imc(kLine), 1.f); }

static void chevron(ImDrawList* dl, ImVec2 c, int dir, uint32_t col) { // 0 down, 1 left
  const float s = 3.5f;
  ImVec2 down[3] = { { c.x - s, c.y - s * 0.5f }, { c.x, c.y + s * 0.5f }, { c.x + s, c.y - s * 0.5f } };
  ImVec2 left[3] = { { c.x + s * 0.5f, c.y - s }, { c.x - s * 0.5f, c.y }, { c.x + s * 0.5f, c.y + s } };
  dl->AddPolyline(dir ? left : down, 3, imc(col), 0, 1.6f);
}

static void dots(ImDrawList* dl, ImVec2 c, uint32_t col) {
  for (int d = -1; d <= 1; d++) dl->AddCircleFilled({ c.x + d * 5.f, c.y }, 1.6f, imc(col), 10);
}

static bool crossButton(const char* id, ImVec2 p, float sz) {
  ImGui::SetCursorScreenPos(p);
  bool clicked = ImGui::InvisibleButton(id, { sz, sz });
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hov) dl->AddRectFilled(p, { p.x + sz, p.y + sz }, imc(kHot), 4.f);
  ImU32 c = imc(hov ? kText : kFaint);
  float m = sz * 0.5f, r = 3.5f;
  dl->AddLine({ p.x + m - r, p.y + m - r }, { p.x + m + r, p.y + m + r }, c, 1.5f);
  dl->AddLine({ p.x + m - r, p.y + m + r }, { p.x + m + r, p.y + m - r }, c, 1.5f);
  return clicked;
}

static bool button(const char* label, ImVec2 p, float w, float h, bool primary = false) {
  ImGui::SetCursorScreenPos(p);
  bool clicked = ImGui::InvisibleButton(label, { w, h });
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  uint32_t bg = primary ? mix(kAccent, 0xFFFFFFFF, hov ? 0.14f : 0.f) : hov ? kHot : kRaised;
  dl->AddRectFilled(p, { p.x + w, p.y + h }, imc(bg), kRound);
  text(dl, g_fSmall, { p.x + (w - textW(g_fSmall, label)) * 0.5f, midY(g_fSmall, p.y, h) }, primary ? kRail : kText, label);
  return clicked;
}
static float buttonW(const char* label) { return textW(g_fSmall, label) + 28.f; }

// Side-by-side choices; returns the clicked index or -1.
static int segments(const char* id, const std::vector<std::string>& labels, int current, ImVec2 p, float w, float h) {
  int clicked = -1;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, { p.x + w, p.y + h }, imc(kRail), kRound);
  ImGui::PushID(id);
  const float sw = w / (float)labels.size();
  for (int i = 0; i < (int)labels.size(); i++) {
    ImVec2 a{ p.x + i * sw, p.y };
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(a);
    if (ImGui::InvisibleButton("##seg", { sw, h })) clicked = i;
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    if (i == current) dl->AddRectFilled({ a.x + 2.f, a.y + 2.f }, { a.x + sw - 2.f, a.y + h - 2.f }, imc(kHot), 4.f);
    text(dl, g_fSmall, { a.x + (sw - textW(g_fSmall, labels[i].c_str())) * 0.5f, midY(g_fSmall, a.y, h) },
         i == current || hov ? kText : kFaint, labels[i].c_str());
  }
  ImGui::PopID();
  return clicked;
}

// ---------------------------------------------------------------- theme
static void applyColors() {
  kAccent = theme::accent();
  kInk = theme::tint(theme::INK); kRail = theme::tint(theme::RAIL); kRaised = theme::tint(theme::RAISED); kLine = theme::tint(theme::LINE);
  kHover = theme::tint(0xFF212926); kHot = theme::tint(0xFF323D38); kOff = theme::tint(0xFF3A4540);
  ImGuiStyle& st = ImGui::GetStyle();
  auto set = [&](ImGuiCol i, uint32_t c) { st.Colors[i] = cv(c); };
  set(ImGuiCol_Text, kText); set(ImGuiCol_TextDisabled, kFaint);
  set(ImGuiCol_WindowBg, kInk); set(ImGuiCol_ChildBg, 0); set(ImGuiCol_PopupBg, kRail);
  set(ImGuiCol_Border, kLine);
  set(ImGuiCol_FrameBg, kRail); set(ImGuiCol_FrameBgHovered, kRail); set(ImGuiCol_FrameBgActive, kRail);
  set(ImGuiCol_Button, kRaised); set(ImGuiCol_ButtonHovered, kHot); set(ImGuiCol_ButtonActive, kHot);
  set(ImGuiCol_Header, kRaised); set(ImGuiCol_HeaderHovered, kRaised); set(ImGuiCol_HeaderActive, kHot);
  set(ImGuiCol_Separator, kLine);
  set(ImGuiCol_ScrollbarBg, 0); set(ImGuiCol_ScrollbarGrab, kOff);
  set(ImGuiCol_ScrollbarGrabHovered, kFaint); set(ImGuiCol_ScrollbarGrabActive, kFaint);
  set(ImGuiCol_NavHighlight, 0);
}

void applyTheme(float density) {
  using theme::FontWeight;
  g_fMain = theme::loadFont(FontWeight::Regular, 18.f, density); // the first font is the default: HUD text uses it
  g_fStrong = theme::loadFont(FontWeight::Semibold, 18.f, density);
  g_fSmall = theme::loadFont(FontWeight::Regular, 16.f, density);
  g_fKey = theme::loadFont(FontWeight::Semibold, 14.f, density);
  g_fTitle = theme::loadFont(FontWeight::Bold, 25.f, density);

  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = kWinRound; st.ChildRounding = 0.f; st.FrameRounding = kRound;
  st.PopupRounding = kRound; st.GrabRounding = 3.f; st.ScrollbarRounding = 3.f;
  st.WindowBorderSize = 1.f; st.PopupBorderSize = 1.f; st.ChildBorderSize = 0.f; st.FrameBorderSize = 0.f;
  st.WindowPadding = { 8.f, 8.f }; st.FramePadding = { 10.f, 5.f };
  st.ItemSpacing = { 8.f, 4.f }; st.ItemInnerSpacing = { 6.f, 4.f };
  st.ScrollbarSize = 7.f; st.GrabMinSize = 10.f;
  applyColors();
}

// ---------------------------------------------------------------- switch (draw only)
static constexpr ImVec2 kSwitch(34.f, 18.f);

static void drawSwitch(ImDrawList* dl, ImVec2 p, const std::string& id, bool on) {
  auto [it, fresh] = g_knob.try_emplace(id, on ? 1.f : 0.f);
  float& t = it->second;
  t += ((on ? 1.f : 0.f) - t) * std::min(1.f, ImGui::GetIO().DeltaTime * 18.f);
  dl->AddRectFilled(p, { p.x + kSwitch.x, p.y + kSwitch.y }, imc(mix(kOff, kAccent, t)), 5.f);
  const float x = p.x + 3.f + t * (kSwitch.x - 20.f);
  dl->AddRectFilled({ x, p.y + 3.f }, { x + 14.f, p.y + kSwitch.y - 3.f }, imc(mix(kDim, kRail, t)), 3.f);
}

// ---------------------------------------------------------------- keycaps
static std::string keyLabel(const std::string& id, int key, const char* unset) {
  return g_captureTarget == id ? "Press a key" : key ? keys::name(key) : unset;
}
static float keyW(const std::string& label) { return std::max(26.f, textW(g_fKey, label.c_str()) + 16.f); }

static void drawKeycap(ImDrawList* dl, ImVec2 p, float w, const std::string& label, bool hot, bool lit) {
  const float h = 24.f, lift = 3.f;
  dl->AddRectFilled(p, { p.x + w, p.y + h }, imc(lit ? mix(kAccent, kRail, 0.45f) : theme::tint(0xFF0E1210)), 5.f);
  dl->AddRectFilled(p, { p.x + w, p.y + h - lift }, imc(lit ? kAccent : theme::tint(hot ? 0xFF46534D : 0xFF37433D)), 5.f);
  text(dl, g_fKey, { p.x + (w - textW(g_fKey, label.c_str())) * 0.5f, midY(g_fKey, p.y, h - lift) }, lit ? kRail : kText, label.c_str());
}

// Click, then press any key (Esc clears, a click elsewhere or the menu key cancels).
static void keyControl(const std::string& id, int* key, float right, float y, float rowH) {
  const bool capturing = g_captureTarget == id;
  const std::string label = keyLabel(id, *key, "Not set");
  const float w = keyW(label);
  ImVec2 p{ right - w, y + (rowH - 24.f) * 0.5f };
  ImGui::PushID(id.c_str());
  ImGui::SetCursorScreenPos(p);
  if (ImGui::InvisibleButton("##key", { w, 24.f })) {
    g_captureTarget = id;
    g_captureSeq = client().keySeq.load();
  }
  ImGui::PopID();
  const bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (*key || capturing) drawKeycap(dl, p, w, label, hov, capturing);
  else {
    dl->AddRect(p, { p.x + w, p.y + 23.f }, imc(hov ? kFaint : kOff), 5.f);
    text(dl, g_fKey, { p.x + (w - textW(g_fKey, label.c_str())) * 0.5f, midY(g_fKey, p.y, 23.f) }, hov ? kText : kFaint, label.c_str());
  }
  if (hov && !capturing && hoverDelay()) tooltip("Click, then press a key. Esc clears it.");
  if (!capturing) return;
  if (client().keySeq.load() != g_captureSeq) {
    int k = client().lastKey.load();
    if (k != client().menuKey) {
      *key = k == keys::K_ESCAPE ? 0 : k;
      client().scheduleSave();
    }
    g_captureTarget.clear();
  } else if (!hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    g_captureTarget.clear();
  }
}

// ---------------------------------------------------------------- setting controls
static void settingLabel(ImVec2 p, float maxW, float h, const std::string& label, const std::string& tip) {
  bool cut = false;
  std::string shown = fit(g_fSmall, label, maxW, &cut);
  text(ImGui::GetWindowDrawList(), g_fSmall, { p.x, midY(g_fSmall, p.y, h) }, kDim, shown.c_str());
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy({ std::max(1.f, maxW), h });
  if ((cut || !tip.empty()) && hoverDelay()) tooltip((cut && !tip.empty() ? label + "\n" + tip : cut ? label : tip).c_str());
}

static void settingControl(const std::string& owner, Setting& s, float w) {
  ImGui::PushID(s.id.c_str());
  ImGui::PushFont(g_fSmall);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float rowH = kSetRow;
  switch (s.type) {
    case SettingType::Bool: {
      if (ImGui::InvisibleButton("sw", { w, rowH })) { s.b = !s.b; client().scheduleSave(); }
      settingLabel(p, w - kSwitch.x - 12.f, rowH, s.label, s.tooltip);
      drawSwitch(dl, { p.x + w - kSwitch.x, p.y + (rowH - kSwitch.y) * 0.5f }, owner + "/" + s.id, s.b);
      break;
    }
    case SettingType::Float: {
      rowH = 52.f;
      char fmt[16], val[32];
      snprintf(fmt, sizeof(fmt), "%%.%df", s.decimals);
      snprintf(val, sizeof(val), fmt, s.f);
      float vw = textW(g_fSmall, val);
      settingLabel({ p.x, p.y + 4.f }, w - vw - 12.f, 22.f, s.label, s.tooltip);
      // ImGui's own slider underneath (dragging, Ctrl+click to type a value), drawn over by hand
      ImGui::SetCursorScreenPos({ p.x, p.y + 27.f });
      ImGui::SetNextItemWidth(w);
      bool typing = ImGui::TempInputIsActive(ImGui::GetID("##f"));
      if (!typing)
        for (ImGuiCol c : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                            ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_Text })
          ImGui::PushStyleColor(c, 0u);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 4.f, 1.f });
      float v = s.f;
      if (ImGui::SliderFloat("##f", &v, s.min, s.max, fmt)) { s.f = v; client().scheduleSave(); }
      bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
      ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      ImGui::PopStyleVar();
      if (!typing) {
        ImGui::PopStyleColor(6);
        text(dl, g_fSmall, { p.x + w - vw, midY(g_fSmall, p.y + 4.f, 22.f) }, kText, val);
        float t = s.max > s.min ? std::clamp((s.f - s.min) / (s.max - s.min), 0.f, 1.f) : 0.f;
        float y = std::floor((a.y + b.y) * 0.5f), x = a.x + 7.f + t * (b.x - a.x - 14.f);
        dl->AddRectFilled({ a.x, y - 2.f }, { b.x, y + 2.f }, imc(kOff), 2.f);
        dl->AddRectFilled({ a.x, y - 2.f }, { x, y + 2.f }, imc(kAccent), 2.f);
        dl->AddRectFilled({ x - 6.f, y - 9.f }, { x + 6.f, y + 9.f }, imc(kInk), 4.f);
        dl->AddRectFilled({ x - 4.f, y - 7.f }, { x + 4.f, y + 7.f }, imc(hot ? 0xFFFFFFFF : kText), 3.f);
      }
      break;
    }
    case SettingType::Enum: {
      float need = 0.f;
      for (auto& o : s.options) need = std::max(need, textW(g_fSmall, o.c_str()) + 22.f);
      need *= (float)s.options.size();
      if (s.options.size() <= 3 && need <= w - textW(g_fSmall, s.label.c_str()) - 14.f) {
        settingLabel(p, w - need - 12.f, rowH, s.label, s.tooltip);
        int k = segments("##e", s.options, s.i, { p.x + w - need, p.y + 4.f }, need, 28.f);
        if (k >= 0 && k != s.i) { s.i = k; client().scheduleSave(); }
        break;
      }
      float cw = std::min(w * 0.55f, 190.f);
      settingLabel(p, w - cw - 12.f, rowH, s.label, s.tooltip);
      ImGui::SetCursorScreenPos({ p.x + w - cw, p.y + 4.f });
      ImGui::SetNextItemWidth(cw);
      const char* cur = s.i >= 0 && s.i < (int)s.options.size() ? s.options[s.i].c_str() : "";
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8.f, 8.f });
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 8.f });
      bool open = ImGui::BeginCombo("##e", fit(g_fSmall, cur, cw - 36.f).c_str(), ImGuiComboFlags_NoArrowButton);
      if (!open) {
        ImVec2 fa = ImGui::GetItemRectMin(), fb = ImGui::GetItemRectMax();
        chevron(dl, { fb.x - 14.f, (fa.y + fb.y) * 0.5f }, 0, ImGui::IsItemHovered() ? kText : kDim);
      } else {
        for (int i = 0; i < (int)s.options.size(); i++)
          if (ImGui::Selectable(s.options[i].c_str(), i == s.i)) { s.i = i; client().scheduleSave(); }
        ImGui::EndCombo();
      }
      ImGui::PopStyleVar(2);
      break;
    }
    case SettingType::Key:
      settingLabel(p, w * 0.55f, rowH, s.label, s.tooltip);
      keyControl("key:" + owner + "/" + s.id, &s.key, p.x + w, p.y, rowH);
      break;
    case SettingType::Color: {
      settingLabel(p, w - 46.f, rowH, s.label, s.tooltip);
      ImGui::SetCursorScreenPos({ p.x + w - kSwitch.x, p.y + 9.f });
      float col[4] = { theme::r(s.color), theme::g(s.color), theme::b(s.color), theme::a(s.color) };
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12.f, 12.f });
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 8.f });
      if (ImGui::ColorButton("##swatch", { col[0], col[1], col[2], col[3] }, ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder, kSwitch))
        ImGui::OpenPopup("##pick");
      if (ImGui::BeginPopup("##pick")) {
        ImGui::SetNextItemWidth(210.f);
        if (ImGui::ColorPicker4("##c", col, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoSmallPreview)) {
          auto byte = [](float x) { return (uint32_t)(std::clamp(x, 0.f, 1.f) * 255.f + 0.5f); };
          s.color = (byte(col[3]) << 24) | (byte(col[0]) << 16) | (byte(col[1]) << 8) | byte(col[2]);
          client().scheduleSave();
        }
        ImGui::EndPopup();
      }
      ImGui::PopStyleVar(2);
      break;
    }
    case SettingType::Str:
      rowH = 64.f;
      settingLabel({ p.x, p.y + 4.f }, w, 24.f, s.label, s.tooltip);
      ImGui::SetCursorScreenPos({ p.x, p.y + 30.f });
      ImGui::SetNextItemWidth(w);
      if (ImGui::InputText("##s", &s.s)) client().scheduleSave();
      break;
  }
  rowEnd(p, w, rowH);
  ImGui::PopFont();
  ImGui::PopID();
}

static void starShape(ImDrawList* dl, ImVec2 c, float r, uint32_t color, bool filled) {
  constexpr float kPi = 3.14159265f;
  ImVec2 pts[10];
  for (int i = 0; i < 10; i++) {
    float a = -kPi * 0.5f + i * kPi * 0.2f, rad = i % 2 ? r * 0.45f : r;
    pts[i] = { c.x + std::cos(a) * rad, c.y + std::sin(a) * rad };
  }
  if (filled) for (int i = 0; i < 10; i++) dl->AddTriangleFilled(c, pts[i], pts[(i + 1) % 10], imc(color));
  else dl->AddPolyline(pts, 10, imc(color), ImDrawFlags_Closed, 1.4f);
}

static bool starButton(Module& m, ImVec2 p, float sz) {
  ImGui::SetCursorScreenPos(p);
  bool clicked = ImGui::InvisibleButton("##star", { sz, sz });
  bool hov = ImGui::IsItemHovered();
  starShape(ImGui::GetWindowDrawList(), { p.x + sz * 0.5f, p.y + sz * 0.5f }, 8.f, m.favorite ? kAccent : hov ? kText : kFaint, m.favorite);
  if (hov) tooltip(m.favorite ? "Remove from favorites" : "Add to favorites");
  if (clicked) { m.favorite = !m.favorite; client().scheduleSave(); }
  return clicked;
}

// ---------------------------------------------------------------- pages
enum Page { PCombat, PVisual, PMovement, PUtility, PFavorites, PHud, PFriends, PMacros, PProfiles, PSettings, PCount };
static const char* kPageNames[PCount] = { "Combat", "Visual", "Movement", "Utility", "Favorites", "HUD", "Friends", "Macros", "Profiles", "Settings" };
static const char* kAppearance = "@appearance"; // the menu's own settings, listed on the Settings page

struct HudElement { const char* id; const char* label; };
static const HudElement kHudElements[] = {
  { "hud", "Text HUD" }, { "duel-info", "Duel info" }, { "target-info", "Target info" }, { "radar", "Radar" },
  { "inventory-hud", "Inventory" }, { "prime-chunk-finder", "Prime chunk finder" }, { "player-bypass", "Player bypass" },
};
static const HudElement* hudElement(const std::string& id) {
  for (auto& h : kHudElements) if (id == h.id) return &h;
  return nullptr;
}

static int g_page = PCombat;
static std::string g_sel[PCount];
static bool g_detail = false;    // narrow window: the settings cover the list
static bool g_onlyOn = false;
static bool g_layout = false;    // the HUD layout editor instead of the window
static char g_search[96] = "";
static ImVec2 g_pos{ -1.f, -1.f };
static constexpr ImGuiWindowFlags kBare = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollWithMouse;

static std::vector<Module*> pageModules(int page, const std::string& q) {
  std::vector<Module*> out;
  if (page == PHud && q.empty()) {
    for (auto& h : kHudElements) if (Module* m = client().mm().byId(h.id)) out.push_back(m);
    return out;
  }
  for (auto& m : client().mm().modules) {
    if (!q.empty()) {
      if (contains(lower(m->name), q) || contains(lower(m->id), q)) out.push_back(m.get());
      continue;
    }
    if (m->id == "friends" || m->id == "macros") continue;
    if (page <= PUtility ? m->category == (Category)page : page == PFavorites ? m->favorite : page == PSettings && m->category == Category::Options)
      out.push_back(m.get());
  }
  std::stable_sort(out.begin(), out.end(), [&](Module* a, Module* b) {
    if (!q.empty()) {
      bool x = lower(a->name).rfind(q, 0) == 0, y = lower(b->name).rfind(q, 0) == 0;
      if (x != y) return x;
    }
    return lower(a->name) < lower(b->name);
  });
  return out;
}

static void selectProfile(const std::string& name) {
  if (!client().worldModulesAvailable()) {
    client().notify("Load profiles from the title screen or a local world.");
    return;
  }
  for (auto& m : client().mm().modules)
    if (m->enabled.load()) m->setEnabled(false);
  if (client().loadConfig(name)) client().currentConfig = name;
}

// ---------------------------------------------------------------- module list
static constexpr float kRowH = 54.f;

static bool listRow(const char* id, const std::string& name, const std::string& desc, bool selected, bool bright, float w, float reserve) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::PushID(id);
  bool clicked = ImGui::InvisibleButton("##row", { w - reserve, kRowH - 2.f });
  bool hov = ImGui::IsItemHovered();
  ImGui::PopID();
  if (selected || hov) dl->AddRectFilled(p, { p.x + w, p.y + kRowH - 2.f }, imc(selected ? kRaised : kHover), kRound);
  const float tw = w - reserve - 16.f;
  if (desc.empty()) {
    text(dl, g_fStrong, { p.x + 12.f, midY(g_fStrong, p.y, kRowH - 2.f) }, bright || selected ? kText : kDim, fit(g_fStrong, name, tw).c_str());
  } else {
    text(dl, g_fStrong, { p.x + 12.f, p.y + 8.f }, bright || selected ? kText : kDim, fit(g_fStrong, name, tw).c_str());
    bool cut = false;
    std::string shown = fit(g_fSmall, desc, tw, &cut);
    text(dl, g_fSmall, { p.x + 12.f, p.y + 28.f }, kFaint, shown.c_str());
    if (cut && hoverDelay()) tooltip(desc.c_str());
  }
  return clicked;
}

static void moduleRow(Module& m, float w, bool showCategory) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool on = m.enabled.load();
  const std::string key = m.bindKey ? keys::name(m.bindKey) : "";
  const std::string cat = showCategory ? (m.category == Category::Options ? "Settings" : categoryName(m.category)) : "";
  const float swW = kSwitch.x + 24.f, kw = key.empty() ? 0.f : keyW(key) + 8.f, cw = cat.empty() ? 0.f : textW(g_fSmall, cat.c_str()) + 12.f;
  const HudElement* he = g_page == PHud && !showCategory ? hudElement(m.id) : nullptr;
  if (listRow(m.id.c_str(), he ? he->label : m.name, m.desc, g_sel[g_page] == m.id, on, w, swW + kw + cw)) {
    g_sel[g_page] = m.id;
    g_detail = true;
  }
  if (!cat.empty()) text(dl, g_fSmall, { p.x + w - swW - kw - cw + 6.f, midY(g_fSmall, p.y, kRowH - 2.f) }, kFaint, cat.c_str());
  if (!key.empty()) drawKeycap(dl, { p.x + w - swW - kw + 6.f, p.y + (kRowH - 26.f) * 0.5f }, kw - 8.f, key, false, false);
  ImGui::PushID(m.id.c_str());
  ImGui::SetCursorScreenPos({ p.x + w - swW, p.y });
  if (ImGui::InvisibleButton("##sw", { swW, kRowH - 2.f })) { client().setModuleEnabled(&m, !on); on = m.enabled.load(); }
  ImGui::PopID();
  drawSwitch(dl, { p.x + w - kSwitch.x - 12.f, p.y + (kRowH - 2.f - kSwitch.y) * 0.5f }, "m:" + m.id, on);
  rowEnd(p, w, kRowH);
}

static void emptyState(const std::string& title, const std::string& hint, float w) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  text(dl, g_fStrong, { p.x + 12.f, p.y + 12.f }, kText, title.c_str());
  float h = paragraph(dl, g_fSmall, { p.x + 12.f, p.y + 36.f }, std::min(w - 24.f, 380.f), kDim, hint);
  rowEnd(p, w, 48.f + h);
}

// ---------------------------------------------------------------- friends and profiles
static bool nameInput(const char* id, const char* hint, const char* action, std::string& buf, float w) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float bw = buttonW(action), h = 34.f;
  ImGui::PushFont(g_fSmall);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 12.f, (h - g_fSmall->FontSize) * 0.5f });
  ImGui::SetNextItemWidth(w - bw - 8.f);
  bool go = ImGui::InputTextWithHint(id, hint, &buf, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::PopStyleVar();
  ImGui::PopFont();
  go |= button(action, { p.x + w - bw, p.y }, bw, h, !trim(buf).empty());
  rowEnd(p, w, h + 12.f);
  return go && !trim(buf).empty();
}

static void friendsList(float w) {
  static std::string buf;
  if (nameInput("##friend", "Minecraft username", "Add friend", buf, w)) { friends.add(trim(buf)); friends.save(); buf.clear(); }
  std::vector<std::string> names = friends.snapshot();
  const auto& online = client().snap().playerNames;
  auto isOn = [&](const std::string& n) {
    std::string ln = lower(n);
    for (auto& o : online) if (lower(o) == ln) return true;
    return false;
  };
  std::stable_sort(names.begin(), names.end(), [&](const std::string& a, const std::string& b) { return isOn(a) && !isOn(b); });
  if (names.empty()) emptyState("No friends yet", "Add a username above, or middle-click a player in the game.", w);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (auto& n : names) {
    ImGui::PushID(n.c_str());
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = 42.f;
    bool on = isOn(n);
    text(dl, g_fStrong, { p.x + 12.f, midY(g_fStrong, p.y, h) }, on ? kText : kDim, fit(g_fStrong, n, w - 130.f).c_str());
    const char* state = on ? "Online" : "Offline";
    text(dl, g_fSmall, { p.x + w - 44.f - textW(g_fSmall, state), midY(g_fSmall, p.y, h) }, on ? kAccent : kFaint, state);
    if (crossButton("##rm", { p.x + w - 34.f, p.y + 9.f }, 24.f)) { friends.remove(n); friends.save(); }
    if (ImGui::IsItemHovered()) tooltip("Remove friend");
    line(dl, { p.x + 12.f, p.y + h }, { p.x + w, p.y + h });
    rowEnd(p, w, h + 1.f);
    ImGui::PopID();
  }
}

static void profilesList(float w) {
  static std::string buf;
  if (nameInput("##profile", "Name for a new profile", "Create profile", buf, w)) {
    client().saveConfig(trim(buf));
    client().currentConfig = trim(buf);
    buf.clear();
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto profiles = client().listConfigs();
  if (profiles.empty()) emptyState("No saved profiles", "Create one to keep the current modules and settings.", w);
  for (auto& cn : profiles) {
    ImGui::PushID(cn.c_str());
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = 42.f;
    bool active = cn == client().currentConfig;
    if (ImGui::InvisibleButton("##load", { w - 40.f, h - 2.f }) && !active) selectProfile(cn);
    bool hov = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos({ p.x + w - 40.f, p.y });
    if (ImGui::InvisibleButton("##more", { 40.f, h - 2.f })) ImGui::OpenPopup("##profilemenu");
    bool more = ImGui::IsItemHovered();
    if (active || hov || more) dl->AddRectFilled(p, { p.x + w, p.y + h - 2.f }, imc(active ? kRaised : kHover), kRound);
    const char* state = active ? "Loaded" : hov ? "Load" : "";
    text(dl, g_fStrong, { p.x + 12.f, midY(g_fStrong, p.y, h - 2.f) }, active || hov ? kText : kDim, fit(g_fStrong, cn, w - 130.f).c_str());
    text(dl, g_fSmall, { p.x + w - 48.f - textW(g_fSmall, state), midY(g_fSmall, p.y, h - 2.f) }, active ? kAccent : kDim, state);
    dots(dl, { p.x + w - 21.f, p.y + (h - 2.f) * 0.5f }, more ? kText : kFaint);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12.f, 10.f });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 8.f });
    ImGui::PushFont(g_fSmall);
    if (ImGui::BeginPopup("##profilemenu")) {
      if (ImGui::Selectable("Save current settings here")) client().saveConfig(cn);
      // the loaded one would come straight back with the next save
      if (ImGui::Selectable("Delete profile", false, active ? ImGuiSelectableFlags_Disabled : 0)) client().deleteConfig(cn);
      ImGui::EndPopup();
    }
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    rowEnd(p, w, h);
    ImGui::PopID();
  }
}

// ---------------------------------------------------------------- settings of the selection
static void appearanceRows(float w) {
  Module* o = client().mm().byId("options");
  Setting* hue = o ? o->find("options-gui-hue") : nullptr;
  Setting* bg = o ? o->find("options-menu-background") : nullptr;
  Setting* blur = o ? o->find("options-menu-blur") : nullptr;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hue) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    text(dl, g_fSmall, { p.x, midY(g_fSmall, p.y, 30.f) }, kDim, "Accent color");
    static const float kHues[] = { 87.f, 150.f, 190.f, 222.f, 275.f, 330.f, 8.f, 38.f };
    const int n = IM_ARRAYSIZE(kHues);
    const float gap = 6.f, sw = (w - gap * (n - 1)) / n;
    for (int i = 0; i < n; i++) {
      ImVec2 a{ p.x + i * (sw + gap), p.y + 32.f }, b{ a.x + sw, a.y + 26.f };
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(a);
      if (ImGui::InvisibleButton("##hue", { sw, 26.f })) { hue->f = kHues[i]; client().scheduleSave(); }
      bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      dl->AddRectFilled(a, b, imc(theme::hueColor(kHues[i])), 4.f);
      if (std::fabs(hue->f - kHues[i]) < 0.5f) { dl->AddRect(a, b, imc(kText), 4.f, 0, 2.f); dl->AddRect({ a.x + 2.f, a.y + 2.f }, { b.x - 2.f, b.y - 2.f }, imc(kInk), 3.f, 0, 2.f); }
      else if (hov) dl->AddRect(a, b, imc(kText), 4.f, 0, 1.f);
    }
    rowEnd(p, w, 68.f);
    settingControl("menu", *hue, w);
  }
  if (bg && client().menuBackdropControl.load()) {
    settingControl("menu", *bg, w);
    if (blur && bg->i == 1) settingControl("menu", *blur, w);
  }
  ImVec2 p = ImGui::GetCursorScreenPos();
  settingLabel(p, w * 0.55f, kSetRow, "Menu key", "Opens and closes this menu");
  int key = client().menuKey; // never none: there would be no way back to this menu
  keyControl("menukey", &key, p.x + w, p.y, kSetRow);
  if (key && key != client().menuKey) { client().menuKey = key; client().scheduleSave(); }
  rowEnd(p, w, kSetRow);
}

static void drawInspector(ImVec2 p, float w, float h, const std::string& id, bool back) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  Module* m = client().mm().byId(id.c_str());
  const bool appearance = id == kAppearance;
  if (!m && !appearance) return;
  const float x = p.x + kPad, cw = w - kPad * 2.f;
  float y = p.y + 20.f + (34.f - g_fTitle->FontSize) * 0.5f;
  if (back) {
    ImGui::SetCursorScreenPos({ x - 8.f, y });
    const char* from = g_search[0] ? "Search results" : kPageNames[g_page];
    if (ImGui::InvisibleButton("##back", { textW(g_fSmall, from) + 30.f, 26.f })) g_detail = false;
    bool hov = ImGui::IsItemHovered();
    chevron(dl, { x + 2.f, y + 13.f }, 1, hov ? kText : kDim);
    text(dl, g_fSmall, { x + 14.f, midY(g_fSmall, y, 26.f) }, hov ? kText : kDim, from);
    y += 32.f;
  }
  const HudElement* he = m ? hudElement(m->id) : nullptr;
  const bool own = m && (m->id == "friends" || m->id == "macros");
  std::string title = appearance ? "Appearance" : m->id == "friends" ? "Friend settings" : g_page == PHud && he ? he->label : m->name;
  text(dl, g_fTitle, { x, y }, kText, fit(g_fTitle, title, cw - (m && !own ? 34.f : 0.f)).c_str());
  ImGui::PushID(id.c_str());
  if (m && !own) starButton(*m, { x + cw - 26.f, y }, 28.f);
  y += 34.f;
  if (m && !m->desc.empty()) y += paragraph(dl, g_fSmall, { x, y }, cw, kDim, m->desc) + 6.f;
  y += 6.f;
  if (m) {
    ImGui::SetCursorScreenPos({ x, y });
    bool on = m->enabled.load();
    if (ImGui::InvisibleButton("##on", { cw, kSetRow })) { client().setModuleEnabled(m, !on); on = m->enabled.load(); }
    text(dl, g_fSmall, { x, midY(g_fSmall, y, kSetRow) }, kText, on ? "On" : "Off");
    drawSwitch(dl, { x + cw - kSwitch.x, y + (kSetRow - kSwitch.y) * 0.5f }, "i:" + m->id, on);
    y += kSetRow;
    text(dl, g_fSmall, { x, midY(g_fSmall, y, kSetRow) }, kText, "Toggle key");
    keyControl("bind:" + m->id, &m->bindKey, x + cw, y, kSetRow);
    y += kSetRow + 8.f;
  }
  line(dl, { x, y }, { x + cw, y });
  y += 8.f;
  ImGui::SetCursorScreenPos({ x, y });
  ImGui::BeginChild("##settings", { cw + 14.f, p.y + h - y - 12.f });
  if (appearance) appearanceRows(cw);
  else {
    bool any = false;
    for (auto& s : m->settings) {
      if (s.id == "options-gui-hue" || s.id == "options-menu-background" || s.id == "options-menu-blur") continue; // on the Appearance page
      settingControl(m->id, s, cw);
      any = true;
    }
    if (!any) {
      ImVec2 e = ImGui::GetCursorScreenPos();
      text(ImGui::GetWindowDrawList(), g_fSmall, { e.x, e.y + 8.f }, kFaint, "Nothing else to set here.");
    }
  }
  ImGui::Dummy({ 1.f, 8.f });
  ImGui::EndChild();
  ImGui::PopID();
}

// ---------------------------------------------------------------- window
static void dragWindow(const char* id, ImVec2 p, ImVec2 size) {
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton(id, { std::max(1.f, size.x), std::max(1.f, size.y) });
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.f)) {
    g_pos.x += ImGui::GetIO().MouseDelta.x;
    g_pos.y += ImGui::GetIO().MouseDelta.y;
  }
}

static void drawRail(ImVec2 p, float w, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, { p.x + w, p.y + h }, imc(kRail), kWinRound, ImDrawFlags_RoundCornersLeft);
  dragWindow("##drag", p, { w, 66.f });
  text(dl, g_fTitle, { p.x + 20.f, midY(g_fTitle, p.y + 20.f, 34.f) }, kText, branding::name);

  int on[4] = {};
  for (auto& m : client().mm().modules)
    if (m->enabled.load() && (int)m->category < 4 && m->id != "macros") on[(int)m->category]++;
  const float rowH = std::min(34.f, (h - 66.f - 24.f - 44.f) / PCount);
  float y = p.y + 66.f;
  for (int i = 0; i < PCount; i++) {
    if (i == PFavorites || i == PFriends) y += 12.f;
    ImVec2 a{ p.x + 10.f, y }, b{ p.x + w - 10.f, y + rowH - 2.f };
    ImGui::SetCursorScreenPos(a);
    if (ImGui::InvisibleButton(kPageNames[i], { b.x - a.x, b.y - a.y })) { g_page = i; g_detail = false; g_search[0] = 0; ImGui::ClearActiveID(); }
    bool hov = ImGui::IsItemHovered(), sel = g_page == i && !g_search[0];
    if (sel || hov) dl->AddRectFilled(a, b, imc(sel ? kRaised : kHover), kRound);
    text(dl, sel ? g_fStrong : g_fMain, { a.x + 10.f, midY(g_fMain, a.y, rowH - 2.f) }, sel || hov ? kText : kDim, kPageNames[i]);
    if (i < 4 && on[i]) {
      std::string n = std::to_string(on[i]);
      text(dl, g_fSmall, { b.x - 10.f - textW(g_fSmall, n.c_str()), midY(g_fSmall, a.y, rowH - 2.f) }, sel ? kAccent : kFaint, n.c_str());
    }
    y += rowH;
  }
  char fps[16];
  snprintf(fps, sizeof(fps), "%d fps", client().fps);
  const float fw = textW(g_fSmall, fps), fy = midY(g_fSmall, p.y + h - 44.f, 40.f);
  text(dl, g_fSmall, { p.x + w - 20.f - fw, fy }, kFaint, fps);
  text(dl, g_fSmall, { p.x + 20.f, fy }, kFaint, fit(g_fSmall, client().currentConfig, w - 52.f - fw).c_str());
}

static void searchBox(ImVec2 p, float w, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::PushFont(g_fSmall);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 32.f, (h - g_fSmall->FontSize) * 0.5f });
  ImGui::SetNextItemWidth(w);
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) ImGui::SetKeyboardFocusHere();
  ImGui::InputTextWithHint("##search", "Search modules", g_search, sizeof(g_search));
  const bool active = ImGui::IsItemActive();
  ImGui::PopStyleVar();
  ImGui::PopFont();
  if (active) dl->AddRect(p, { p.x + w, p.y + h }, imc(kFaint), kRound);
  const ImVec2 c{ p.x + 16.f, p.y + h * 0.5f };
  dl->AddCircle({ c.x - 1.f, c.y - 1.f }, 4.5f, imc(kFaint), 18, 1.5f);
  dl->AddLine({ c.x + 2.4f, c.y + 2.4f }, { c.x + 6.f, c.y + 6.f }, imc(kFaint), 1.7f);
  if (g_search[0] && crossButton("##clear", { p.x + w - 28.f, p.y + (h - 22.f) * 0.5f }, 22.f)) {
    g_search[0] = 0;
    ImGui::ClearActiveID(); // or the box puts the text back
  }
}

static void drawList(ImVec2 p, float w, float h, const std::vector<Module*>& mods, const std::string& q) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float x = p.x + kPad, right = p.x + w - kPad, top = p.y + 20.f, ch = 34.f;
  const bool modulePage = !q.empty() || g_page <= PHud || g_page == PSettings;
  text(dl, g_fTitle, { x, midY(g_fTitle, top, ch) }, kText, q.empty() ? kPageNames[g_page] : "Search");
  const float titleR = x + textW(g_fTitle, q.empty() ? kPageNames[g_page] : "Search") + 16.f;
  float r = right;
  if (modulePage) {
    const float sw = std::min(190.f, right - titleR - 118.f);
    r -= sw;
    searchBox({ r, top }, sw, ch);
    r -= 10.f;
    if (q.empty() && g_page == PHud) {
      const float bw = buttonW("Edit layout");
      if (button("Edit layout", { r - bw, top }, bw, ch)) g_layout = true;
      r -= bw;
    } else if (q.empty() && g_page < PFavorites) {
      int k = segments("##filter", { "All", "On" }, g_onlyOn ? 1 : 0, { r - 96.f, top }, 96.f, ch);
      if (k >= 0) g_onlyOn = k == 1;
      r -= 96.f;
    }
  }
  dragWindow("##drag2", { p.x, p.y }, { w, 18.f });
  dragWindow("##drag3", { p.x, top }, { r - p.x - 8.f, ch });

  ImGui::SetCursorScreenPos({ x - 12.f, top + ch + 16.f });
  ImGui::PushID(q.empty() ? g_page : PCount);
  ImGui::BeginChild("##list", { w - kPad * 2.f + 24.f, p.y + h - (top + ch + 16.f) - 12.f });
  const float lw = w - kPad * 2.f + 12.f;
  if (!modulePage) {
    ImGui::Indent(12.f);
    if (g_page == PFriends) friendsList(lw - 12.f);
    if (g_page == PProfiles) profilesList(std::min(lw - 12.f, 560.f));
    ImGui::Unindent(12.f);
  } else {
    if (g_page == PSettings && q.empty()) {
      ImVec2 a = ImGui::GetCursorScreenPos();
      if (listRow(kAppearance, "Appearance", "Color, background and menu key", g_sel[PSettings] == kAppearance, true, lw, 0.f)) { g_sel[PSettings] = kAppearance; g_detail = true; }
      rowEnd(a, lw, kRowH);
    }
    for (Module* m : mods) moduleRow(*m, lw, !q.empty());
    if (mods.empty()) {
      if (!q.empty()) emptyState("No module called \"" + std::string(g_search) + "\"", "Check the spelling or search for part of the name.", lw);
      else if (g_page == PFavorites) emptyState("No favorites yet", "Click the star next to a module's name to keep it here.", lw);
      else if (g_onlyOn && g_page < PFavorites) emptyState("Nothing is on", std::string("Switch to All to see every ") + lower(kPageNames[g_page]) + " module.", lw);
    }
  }
  ImGui::EndChild();
  ImGui::PopID();
}

static void drawWindow() {
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const float W = std::min(1080.f, disp.x - 24.f), H = std::min(690.f, disp.y - 24.f);
  if (g_pos.x < 0.f) g_pos = { std::floor((disp.x - W) * 0.5f), std::floor((disp.y - H) * 0.5f) };
  g_pos.x = std::clamp(g_pos.x, 0.f, std::max(0.f, disp.x - W));
  g_pos.y = std::clamp(g_pos.y, 0.f, std::max(0.f, disp.y - H));
  const bool wide = W >= 900.f;
  const float railW = wide ? 184.f : 156.f;

  ImGui::SetNextWindowPos({ g_pos.x, std::floor(g_pos.y + (1.f - g_anim) * 10.f) }, ImGuiCond_Always);
  ImGui::SetNextWindowSize({ W, H }, ImGuiCond_Always);
  ImGui::Begin("##menu", nullptr, kBare);
  ImVec2 p = ImGui::GetWindowPos();
  drawRail(p, railW, H);
  const ImVec2 body{ p.x + railW, p.y };
  const float bodyW = W - railW;

  std::string q = lower(trim(g_search));
  std::vector<Module*> mods = pageModules(g_page, q);
  if (g_onlyOn && q.empty() && g_page < PFavorites)
    mods.erase(std::remove_if(mods.begin(), mods.end(), [&](Module* m) { return !m->enabled.load() && m->id != g_sel[g_page]; }), mods.end());
  std::string& sel = g_sel[g_page];
  if (g_page == PFriends) sel = "friends";
  else if (g_page == PMacros && q.empty()) sel = "macros";
  else if (g_page == PSettings && sel.empty()) sel = kAppearance;
  else if (sel != kAppearance && !mods.empty() && std::none_of(mods.begin(), mods.end(), [&](Module* m) { return m->id == sel; })) sel = mods[0]->id;
  const bool hasSel = g_page != PProfiles && (sel == kAppearance || g_page == PFriends || g_page == PMacros || !mods.empty() || !q.empty()) && !sel.empty();

  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (g_page == PMacros && q.empty()) drawInspector(body, std::min(bodyW, 620.f), H, sel, false);
  else if (wide && hasSel) {
    const float iw = 348.f;
    drawList(body, bodyW - iw, H, mods, q);
    line(dl, { p.x + W - iw, p.y + 1.f }, { p.x + W - iw, p.y + H - 1.f });
    drawInspector({ p.x + W - iw, p.y }, iw, H, sel, false);
  } else if (g_detail && hasSel) drawInspector(body, bodyW, H, sel, true);
  else drawList(body, bodyW, H, mods, q);
  ImGui::End();
}

// ---------------------------------------------------------------- HUD layout editor
static void modulePopup(Module& m, const char* title) {
  ImGui::SetNextWindowSizeConstraints({ 320.f, 0.f }, { 320.f, 460.f });
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 16.f, 14.f });
  if (ImGui::BeginPopup("##modsettings")) {
    ImGui::PushFont(g_fStrong);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    ImGui::Dummy({ 1.f, 6.f });
    for (auto& s : m.settings) settingControl(m.id, s, 280.f);
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

static void pinIcon(ImDrawList* dl, ImVec2 c, uint32_t color) {
  const ImU32 col = imc(color);
  dl->AddLine({ c.x - 2.f, c.y + 2.f }, { c.x - 6.f, c.y + 6.f }, col, 1.6f);
  dl->AddLine({ c.x - 4.f, c.y - 2.f }, { c.x + 2.f, c.y + 4.f }, col, 2.2f);
  dl->AddLine({ c.x - 1.f, c.y + 1.f }, { c.x + 4.f, c.y - 4.f }, col, 3.6f);
}

// Handles on the HUD: only here can it be moved. Each element reports where it was drawn.
static constexpr float kHudBar = 30.f;
static void drawHudHandles() {
  ImGuiIO& io = ImGui::GetIO();
  for (auto& he : kHudElements) {
    Module* m = client().mm().byId(he.id);
    if (!m || !m->enabled.load() || m->hudW <= 0.f) continue;
    const float w = std::max(m->hudW, 170.f), h = m->hudH;
    // the title stays on screen: under the element at the very top, pulled in at the right edge
    const float wx = std::clamp(m->hudDrawX, 0.f, std::max(0.f, io.DisplaySize.x - w));
    const bool below = m->hudDrawY < kHudBar;
    const float barY = below ? m->hudDrawY + h : m->hudDrawY - kHudBar;
    const ImVec2 elem{ m->hudDrawX, m->hudDrawY };
    char wname[48];
    snprintf(wname, sizeof(wname), "##hudbox%s", he.id);
    ImGui::SetNextWindowPos({ wx, std::min(barY, elem.y) }, ImGuiCond_Always);
    ImGui::SetNextWindowSize({ w, h + kHudBar }, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::Begin(wname, nullptr, kBare | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto dragArea = [&](const char* id, ImVec2 p, ImVec2 sz) {
      ImGui::SetCursorScreenPos(p);
      ImGui::InvisibleButton(id, { std::max(1.f, sz.x), std::max(1.f, sz.y) });
      bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.f)) {
        m->hudX = std::max(0.f, m->hudDrawX + io.MouseDelta.x);
        m->hudY = std::max(0.f, m->hudDrawY + io.MouseDelta.y);
        m->hudDrawX = m->hudX; m->hudDrawY = m->hudY;
      }
      if (ImGui::IsItemDeactivated()) client().scheduleSave();
      return hot;
    };
    bool dragHot = dragArea("##dragbar", { wx, barY }, { w - 56.f, kHudBar });
    dragHot |= dragArea("##dragelem", { wx, elem.y }, { w, h });
    dl->AddRect(elem, { elem.x + m->hudW, elem.y + h }, imc(dragHot ? kAccent : kDim), 4.f, 0, dragHot ? 1.5f : 1.f);
    dl->AddRectFilled({ wx, barY }, { wx + w, barY + kHudBar }, imc(kRail), 5.f);
    ImGui::PushFont(g_fSmall);
    text(dl, g_fSmall, { wx + 12.f, midY(g_fSmall, barY, kHudBar) }, kText, he.label);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos({ wx + w - 56.f, barY });
    if (ImGui::InvisibleButton("##pin", { 28.f, kHudBar })) { m->hudPinned = !m->hudPinned; client().scheduleSave(); }
    bool pinHot = ImGui::IsItemHovered();
    pinIcon(dl, { wx + w - 42.f, barY + kHudBar * 0.5f }, m->hudPinned ? 0xFFFFFFFF : kFaint);
    if (pinHot) tooltip(m->hudPinned ? "Shown while you play. Click to only show it here" : "Only shown here. Click to show it while you play");
    ImGui::SetCursorScreenPos({ wx + w - 28.f, barY });
    if (ImGui::InvisibleButton("##dots", { 28.f, kHudBar })) ImGui::OpenPopup("##modsettings");
    dots(dl, { wx + w - 14.f, barY + kHudBar * 0.5f }, ImGui::IsItemHovered() ? 0xFFFFFFFF : kDim);
    modulePopup(*m, he.label);
    ImGui::End();
  }
}

static void drawLayout() {
  drawHudHandles();
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const char* hint = "Drag HUD elements into place";
  const float h = 52.f, bw = buttonW("Done"), w = textW(g_fSmall, hint) + bw + 56.f;
  ImGui::SetNextWindowPos({ std::floor((disp.x - w) * 0.5f), disp.y - h - 24.f }, ImGuiCond_Always);
  ImGui::SetNextWindowSize({ w, h }, ImGuiCond_Always);
  ImGui::Begin("##layoutbar", nullptr, kBare);
  ImVec2 p = ImGui::GetWindowPos();
  text(ImGui::GetWindowDrawList(), g_fSmall, { p.x + 20.f, midY(g_fSmall, p.y, h) }, kText, hint);
  if (button("Done", { p.x + w - bw - 10.f, p.y + 10.f }, bw, h - 20.f, true)) g_layout = false;
  ImGui::End();
}

// ---------------------------------------------------------------- where everything is
// One file, not part of the profiles: the window stays put whichever profile is loaded.
static std::string g_saved;
static fs::path statePath() { return dataDir() / "menu.json"; }
static std::string stateJson() {
  nlohmann::json j;
  j["window"] = { g_pos.x, g_pos.y };
  j["page"] = kPageNames[g_page];
  return j.dump();
}
static void stateLoad() {
  std::string data = readFile(statePath());
  if (data.empty()) return;
  try {
    nlohmann::json j = nlohmann::json::parse(data);
    if (j.contains("window") && j["window"].is_array() && j["window"].size() == 2 && j["window"][0].is_number() && j["window"][1].is_number())
      g_pos = { j["window"][0].get<float>(), j["window"][1].get<float>() };
    std::string page = j.value("page", "");
    for (int i = 0; i < PCount; i++) if (page == kPageNames[i]) g_page = i;
  } catch (const nlohmann::json::exception&) { // a damaged file: the defaults
  }
  g_saved = stateJson();
}
static void stateSave() {
  if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return;
  std::string now = stateJson();
  if (now == g_saved) return;
  g_saved = std::move(now);
  writeFile(statePath(), g_saved);
}

// ---------------------------------------------------------------- main render
void render() {
  static bool loaded = false;
  if (!loaded) { loaded = true; stateLoad(); }
  bool open = client().menuOpen.load();
  client().hudEditing.store(false);
  // Esc closes the menu from anywhere; only while a key is being assigned it clears that key
  if (open && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && g_captureTarget.empty()) {
    ImGui::ClearActiveID();
    ImGui::ClosePopupsOverWindow(nullptr, false);
    client().setMenuOpen(false);
    open = false;
  }
  if (!open) g_captureTarget.clear();
  float dt = ImGui::GetIO().DeltaTime;
  g_anim += ((open ? 1.f : 0.f) - g_anim) * std::min(1.f, dt * 16.f);
  if (g_anim < 0.004f && !open) { g_anim = 0.f; g_layout = false; return; }
  if (g_anim > 0.996f && open) g_anim = 1.f;

  client().applyThemeColor();
  applyColors();
  client().hudEditing.store(open && g_layout);

  ImGui::PushStyleColor(ImGuiCol_CheckMark, cv(kAccent));
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, cv((kAccent & 0x00FFFFFF) | 0x66000000));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, g_anim);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.f, 0.f });
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0.f, 0.f });
  ImGui::PushFont(g_fMain);
  if (g_layout) drawLayout();
  else drawWindow();
  ImGui::PopFont();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  if (open) stateSave();
}

} // namespace grinch::internal::menu
