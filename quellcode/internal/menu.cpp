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
#include <string>
#include <vector>

namespace grinch::internal::menu {

static float g_anim = 0;                    // 0 = closed, 1 = open (eased)
static std::string g_captureTarget;         // capture id currently listening for a key
static uint64_t g_captureSeq = 0;
static ImFont* g_fMain = nullptr;
static ImFont* g_fStrong = nullptr;
static ImFont* g_fSmall = nullptr;
static ImFont* g_fTitle = nullptr;
static ImFont* g_fKey = nullptr;

float backdropAlpha() { return g_anim; }

// ---------------------------------------------------------------- palette (0xAARRGGBB)
static uint32_t kInk, kRail, kRaised, kLine, kEdge, kHover, kHot, kText, kDim, kFaint, kAccent, kAccentText, kDark; // see applyColors()
static constexpr uint32_t kOnAccent = theme::ON_ACCENT;

static constexpr float kPad = 18.f, kSetRow = 36.f, kField = 26.f;

// ---------------------------------------------------------------- helpers
static ImVec4 cv(uint32_t c) { return ImVec4(theme::r(c), theme::g(c), theme::b(c), theme::a(c)); }
// through the style, so everything drawn by hand fades with the menu too
static ImU32 imc(uint32_t c) { return ImGui::GetColorU32(cv(c)); }

using theme::mix;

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

// Flat areas with a hairline around them; the corners are only just broken.
static constexpr float kRound = 3.f, kWinRound = 5.f;
static void block(ImDrawList* dl, ImVec2 a, ImVec2 b, uint32_t fill, bool edge = true) {
  a = { std::floor(a.x), std::floor(a.y) }; b = { std::floor(b.x), std::floor(b.y) };
  dl->AddRectFilled(a, b, imc(fill), kRound);
  if (edge) dl->AddRect(a, b, imc(kLine), kRound);
}
// after a text field of ImGui
static void sinkLast() {
  const bool on = ImGui::IsItemActive();
  ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), imc(on ? kDim : kLine), kRound);
}

static void line(ImDrawList* dl, ImVec2 a, ImVec2 b) {
  a = { std::floor(a.x), std::floor(a.y) }; b = { std::floor(b.x), std::floor(b.y) };
  dl->AddRectFilled(a, a.y == b.y ? ImVec2(b.x, b.y + 1.f) : ImVec2(b.x + 1.f, b.y), imc(kLine));
}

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
  if (hov) dl->AddRectFilled(p, { p.x + sz, p.y + sz }, imc(kHot));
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
  block(dl, p, { p.x + w, p.y + h }, primary ? (hov ? mix(kAccent, 0xFFFFFFFF, 0.35f) : kAccent) : hov ? kHot : kInk, !primary);
  text(dl, g_fSmall, { p.x + (w - textW(g_fSmall, label)) * 0.5f, midY(g_fSmall, p.y, h) }, primary ? kOnAccent : kText, label);
  return clicked;
}
static float buttonW(const char* label) { return textW(g_fSmall, label) + 24.f; }

// Side-by-side choices; returns the clicked index or -1.
static int segments(const char* id, const std::vector<std::string>& labels, int current, ImVec2 p, float w, float h) {
  int clicked = -1;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  block(dl, p, { p.x + w, p.y + h }, kInk);
  ImGui::PushID(id);
  const float sw = w / (float)labels.size();
  for (int i = 0; i < (int)labels.size(); i++) {
    ImVec2 a{ p.x + i * sw, p.y };
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(a);
    if (ImGui::InvisibleButton("##seg", { sw, h })) clicked = i;
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    if (i == current) block(dl, { a.x + 2.f, a.y + 2.f }, { a.x + sw - 2.f, a.y + h - 2.f }, kHot, false);
    text(dl, g_fSmall, { a.x + (sw - textW(g_fSmall, labels[i].c_str())) * 0.5f, midY(g_fSmall, a.y, h) },
         i == current || hov ? kText : kFaint, labels[i].c_str());
  }
  ImGui::PopID();
  return clicked;
}

// ---------------------------------------------------------------- theme
static void applyColors() {
  kAccent = theme::accent(); kAccentText = theme::accentText();
  kText = theme::text(); kDim = theme::textDim(); kFaint = theme::textFaint();
  kInk = theme::tint(theme::INK); kRail = theme::tint(theme::RAIL); kRaised = theme::tint(theme::RAISED);
  kHover = theme::tint(0xFF282C2A); kHot = theme::tint(0xFF323D38);
  kLine = mix(kInk, kText, 0.13f); kEdge = mix(kInk, kText, 0.45f); kDark = mix(kInk, 0xFF000000, 0.75f);
  ImGuiStyle& st = ImGui::GetStyle();
  auto set = [&](ImGuiCol i, uint32_t c) { st.Colors[i] = cv(c); };
  set(ImGuiCol_Text, kText); set(ImGuiCol_TextDisabled, kFaint);
  set(ImGuiCol_WindowBg, kInk); set(ImGuiCol_ChildBg, 0); set(ImGuiCol_PopupBg, kInk);
  set(ImGuiCol_Border, mix(kInk, 0xFF000000, 0.75f));
  set(ImGuiCol_FrameBg, kInk); set(ImGuiCol_FrameBgHovered, kInk); set(ImGuiCol_FrameBgActive, kInk);
  set(ImGuiCol_Button, kRaised); set(ImGuiCol_ButtonHovered, kHot); set(ImGuiCol_ButtonActive, kHot);
  set(ImGuiCol_Header, kHot); set(ImGuiCol_HeaderHovered, kHover); set(ImGuiCol_HeaderActive, kHot);
  set(ImGuiCol_Separator, kLine);
  set(ImGuiCol_ScrollbarBg, 0); set(ImGuiCol_ScrollbarGrab, kLine);
  set(ImGuiCol_ScrollbarGrabHovered, kDim); set(ImGuiCol_ScrollbarGrabActive, kDim);
  set(ImGuiCol_NavHighlight, 0);
}

void applyTheme(float density) {
  using theme::FontWeight;
  g_fMain = theme::loadFont(FontWeight::Regular, 18.f, density); // the first font is the default: HUD text uses it
  g_fStrong = theme::loadFont(FontWeight::Semibold, 17.f, density);
  g_fSmall = theme::loadFont(FontWeight::Regular, 16.f, density);
  g_fKey = theme::loadFont(FontWeight::Semibold, 14.f, density);
  g_fTitle = theme::loadFont(FontWeight::Bold, 21.f, density);

  ImGuiStyle& st = ImGui::GetStyle();
  st.ChildRounding = st.GrabRounding = st.ScrollbarRounding = 0.f;
  st.WindowRounding = kWinRound; st.FrameRounding = st.PopupRounding = kRound;
  st.WindowBorderSize = 1.f; st.PopupBorderSize = 1.f; st.ChildBorderSize = 0.f; st.FrameBorderSize = 0.f;
  st.WindowPadding = { 8.f, 8.f }; st.FramePadding = { 10.f, 5.f };
  st.ItemSpacing = { 8.f, 4.f }; st.ItemInnerSpacing = { 6.f, 4.f };
  st.ScrollbarSize = 5.f; st.GrabMinSize = 10.f;
  applyColors();
}

// ---------------------------------------------------------------- switch (draw only)
static constexpr float kBox = 14.f;

static void drawBox(ImDrawList* dl, ImVec2 p, bool on, bool hov) {
  p = { std::floor(p.x), std::floor(p.y) };
  const ImVec2 e{ p.x + kBox, p.y + kBox };
  if (!on) { dl->AddRect(p, e, imc(hov ? kText : kEdge), 2.f); return; }
  dl->AddRectFilled(p, e, imc(kAccent), 2.f);
  if (theme::light()) dl->AddRect(p, e, imc(kEdge), 2.f); // a pastel is faint on white
  const ImVec2 tick[3] = { { p.x + 3.5f, p.y + 7.2f }, { p.x + 6.f, p.y + 9.7f }, { p.x + 10.7f, p.y + 4.6f } };
  dl->AddPolyline(tick, 3, imc(kOnAccent), 0, 1.6f);
}

// ---------------------------------------------------------------- keys
static std::string keyLabel(const std::string& id, int key, const char* unset) {
  return g_captureTarget == id ? "Press a key" : key ? keys::name(key) : unset;
}
static float keyW(const std::string& label) { return std::max(24.f, textW(g_fKey, label.c_str()) + 14.f); }

static void drawKey(ImDrawList* dl, ImVec2 p, float w, const std::string& label, uint32_t col, bool hov, bool lit = false) {
  const float h = 22.f;
  block(dl, p, { p.x + w, p.y + h }, lit ? kAccent : hov ? kHot : kInk, !lit);
  text(dl, g_fKey, { p.x + (w - textW(g_fKey, label.c_str())) * 0.5f, midY(g_fKey, p.y, h) }, lit ? kOnAccent : col, label.c_str());
}

// Click, then press any key (Esc clears, a click elsewhere or the menu key cancels).
static void keyControl(const std::string& id, int* key, float right, float y, float rowH) {
  const bool capturing = g_captureTarget == id;
  const std::string label = keyLabel(id, *key, "Not set");
  const float w = keyW(label);
  ImVec2 p{ right - w, y + (rowH - 22.f) * 0.5f };
  ImGui::PushID(id.c_str());
  ImGui::SetCursorScreenPos(p);
  if (ImGui::InvisibleButton("##key", { w, 22.f })) {
    g_captureTarget = id;
    g_captureSeq = client().keySeq.load();
  }
  ImGui::PopID();
  const bool hov = ImGui::IsItemHovered();
  drawKey(ImGui::GetWindowDrawList(), p, w, label, *key || hov ? kText : kFaint, hov, capturing);
  if (hov && !capturing && hoverDelay()) tooltip("Click, then press a key or a side button of the mouse. Esc clears it.");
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

// ---------------------------------------------------------------- color bars
// A strip of every value there is, with the current one marked. t: 0..1.
template <class ColorAt> static bool colorBar(const char* id, const char* label, float& t, float w, ColorAt at) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos(), a{ p.x, p.y + 24.f }, b{ p.x + w, p.y + 38.f };
  text(dl, g_fSmall, { p.x, midY(g_fSmall, p.y, 22.f) }, kDim, label);
  ImGui::SetCursorScreenPos(a);
  ImGui::InvisibleButton(id, { w, b.y - a.y });
  const bool active = ImGui::IsItemActive(), hot = active || ImGui::IsItemHovered();
  bool changed = false;
  if (active) {
    const float n = std::clamp((ImGui::GetIO().MousePos.x - a.x - 3.f) / (w - 6.f), 0.f, 1.f);
    changed = n != t;
    t = n;
  }
  constexpr int kSteps = 24;
  for (int i = 0; i < kSteps; i++) {
    const float u = (float)i / kSteps, v = (float)(i + 1) / kSteps;
    const ImU32 l = imc(at(u)), r = imc(at(v));
    dl->AddRectFilledMultiColor({ a.x + u * w, a.y }, { a.x + v * w, b.y }, l, r, r, l);
  }
  if (hot) dl->AddRect(a, b, imc(kDim));
  const float x = std::floor(a.x + 3.f + t * (w - 6.f));
  dl->AddRectFilled({ x - 2.f, a.y - 3.f }, { x + 3.f, b.y + 3.f }, imc(0xFF000000), 2.f);
  dl->AddRectFilled({ x - 1.f, a.y - 2.f }, { x + 2.f, b.y + 2.f }, imc(0xFFFFFFFF), 1.f);
  rowEnd(p, w, 50.f);
  return changed;
}

// One color as two bars: the hue of a pastel, and black over that pastel to white.
static uint32_t shade(float hue, float t) {
  const uint32_t c = theme::hueColor(hue * 360.f);
  return t < 0.5f ? mix(0xFF000000, c, t * 2.f) : mix(c, 0xFFFFFFFF, t * 2.f - 1.f);
}
static void colorPicker(Setting& s) {
  static float hue = 0.f, tone = 0.5f, alpha = 1.f;
  if (ImGui::IsWindowAppearing()) {
    const uint32_t c = theme::pastel(s.color);
    float sat, val;
    ImGui::ColorConvertRGBtoHSV(theme::r(c), theme::g(c), theme::b(c), hue, sat, val);
    // less brightness is towards black, less color towards white
    tone = sat < 0.02f ? (val > 0.5f ? 0.5f + val * 0.5f : val * 0.5f)
         : sat < theme::kSoft - 0.02f && val > theme::kBright ? 1.f - 0.5f * sat / theme::kSoft : 0.5f * std::min(1.f, val / theme::kBright);
    alpha = theme::a(c);
  }
  bool changed = colorBar("##hue", "Color", hue, 230.f, [](float t) { return theme::hueColor(t * 360.f); });
  changed |= colorBar("##tone", "Black to white", tone, 230.f, [](float t) { return shade(hue, t); });
  changed |= colorBar("##alpha", "Opacity", alpha, 230.f, [](float t) { return mix(kInk, shade(hue, tone), t); });
  if (!changed) return;
  s.color = (shade(hue, tone) & 0x00FFFFFFu) | (uint32_t)(alpha * 255.f + 0.5f) << 24;
  client().scheduleSave();
}

// ---------------------------------------------------------------- setting controls
static void settingLabel(ImVec2 p, float maxW, float h, const std::string& label, const std::string& tip) {
  bool cut = false;
  std::string shown = fit(g_fSmall, label, maxW, &cut);
#ifdef GRINCH_TRACE
  static std::string told; // each cut label once
  if (cut && told.find("|" + label + "|") == std::string::npos) { told += "|" + label + "|"; dlogf("LOG cut label: %s -> %s", label.c_str(), shown.c_str()); }
#endif
  text(ImGui::GetWindowDrawList(), g_fSmall, { p.x, midY(g_fSmall, p.y, h) }, kDim, shown.c_str());
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy({ std::max(1.f, maxW), h });
  if ((cut || !tip.empty()) && hoverDelay()) tooltip((cut && !tip.empty() ? label + "\n" + tip : cut ? label : tip).c_str());
}

// The track of a slider: filled from t0 to t1, with a block to grab at t1 (or at both ends).
static constexpr float kGrab = 8.f;
static void drawTrack(ImDrawList* dl, ImVec2 p, float w, float t0, float t1, bool hot, int grabs) {
  auto x = [&](float t) { return std::floor(p.x + t * (w - kGrab)) + kGrab * 0.5f; };
  const float y = p.y + 7.f, from = grabs == 2 ? x(t0) : p.x;
  dl->AddRectFilled({ p.x, y }, { p.x + w, y + 2.f }, imc(mix(kInk, kText, 0.22f)));
  dl->AddRectFilled({ from, y }, { x(t1), y + 2.f }, imc(kAccentText));
  for (int i = 0; i < grabs; i++) {
    const float g = x(i ? t0 : t1), r = hot ? 6.f : 5.f;
    dl->AddRectFilled({ g - 2.f, y + 1.f - r }, { g + 2.f, y + 1.f + r }, imc(hot ? kText : kAccentText), 1.f);
  }
}

// A drop-down; returns the picked index or -1.
static int dropdown(const char* id, const std::vector<std::string>& options, int current, ImVec2 p, float w) {
  int picked = -1;
  ImGui::SetCursorScreenPos(p);
  ImGui::SetNextItemWidth(w);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8.f, 8.f });
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 8.f });
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 8.f, (kField - g_fSmall->FontSize) * 0.5f });
  const bool open = ImGui::BeginCombo(id, "", ImGuiComboFlags_NoArrowButton);
  const bool hov = !open && ImGui::IsItemHovered();
  if (open) {
    for (int i = 0; i < (int)options.size(); i++)
      if (ImGui::Selectable(options[i].c_str(), i == current)) picked = i;
    ImGui::EndCombo();
  }
  ImGui::PopStyleVar(3);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  block(dl, p, { p.x + w, p.y + kField }, hov || open ? kHot : kInk);
  if (current >= 0 && current < (int)options.size())
    text(dl, g_fSmall, { p.x + 8.f, midY(g_fSmall, p.y, kField) }, kText, fit(g_fSmall, options[current], w - 28.f).c_str());
  chevron(dl, { p.x + w - 12.f, p.y + kField * 0.5f }, 0, hov ? kText : kDim);
  return picked;
}

static void settingControl(const std::string& owner, Setting& s, float w) {
  ImGui::PushID(s.id.c_str());
  ImGui::PushFont(g_fSmall);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float rowH = kSetRow;
  switch (s.type) {
    case SettingType::Bool: {
      rowH = 30.f;
      if (ImGui::InvisibleButton("sw", { w, rowH })) { s.b = !s.b; client().scheduleSave(); }
      const bool hov = ImGui::IsItemHovered();
      settingLabel({ p.x + kBox + 10.f, p.y }, w - kBox - 10.f, rowH, s.label, s.tooltip);
      drawBox(dl, { p.x, p.y + (rowH - kBox) * 0.5f }, s.b, hov);
      break;
    }
    case SettingType::Float: {
      rowH = 48.f;
      const float h = 16.f, ty = p.y + 24.f;
      char fmt[16], val[32];
      snprintf(fmt, sizeof(fmt), "%%.%df", s.decimals);
      snprintf(val, sizeof(val), fmt, s.f);
      const float vw = textW(g_fSmall, val);
      settingLabel(p, w - vw - 12.f, 24.f, s.label, s.tooltip);
      text(dl, g_fSmall, { p.x + w - vw, midY(g_fSmall, p.y, 24.f) }, kText, val);
      // ImGui's own slider underneath (dragging, Ctrl+click to type a value), drawn over by hand
      ImGui::SetCursorScreenPos({ p.x, ty });
      ImGui::SetNextItemWidth(w);
      const bool typing = ImGui::TempInputIsActive(ImGui::GetID("##f"));
      if (!typing)
        for (ImGuiCol c : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                            ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_Text })
          ImGui::PushStyleColor(c, 0u);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 6.f, (h - g_fSmall->FontSize) * 0.5f });
      float v = s.f;
      if (ImGui::SliderFloat("##f", &v, s.min, s.max, fmt, ImGuiSliderFlags_AlwaysClamp)) { s.f = std::clamp(v, s.min, s.max); client().scheduleSave(); } // rounding may leave the range
      const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
      ImGui::PopStyleVar();
      if (!typing) {
        ImGui::PopStyleColor(6);
        const float t = s.max > s.min ? std::clamp((s.f - s.min) / (s.max - s.min), 0.f, 1.f) : 0.f;
        drawTrack(dl, { p.x, ty }, w, 0.f, t, hot, 1);
      }
      break;
    }
    case SettingType::Enum: {
      float need = 0.f;
      for (auto& o : s.options) need = std::max(need, textW(g_fSmall, o.c_str()) + 22.f);
      need *= (float)s.options.size();
      if (s.options.size() <= 3 && need <= w - textW(g_fSmall, s.label.c_str()) - 14.f) {
        settingLabel(p, w - need - 12.f, rowH, s.label, s.tooltip);
        int k = segments("##e", s.options, s.i, { p.x + w - need, p.y + 5.f }, need, kField);
        if (k >= 0 && k != s.i) { s.i = k; client().scheduleSave(); }
        break;
      }
      float cw = std::min(w * 0.55f, 190.f);
      settingLabel(p, w - cw - 12.f, rowH, s.label, s.tooltip);
      if (int k = dropdown("##e", s.options, s.i, { p.x + w - cw, p.y + 5.f }, cw); k >= 0) { s.i = k; client().scheduleSave(); }
      break;
    }
    case SettingType::Key:
      settingLabel(p, w * 0.55f, rowH, s.label, s.tooltip);
      keyControl("key:" + owner + "/" + s.id, &s.key, p.x + w, p.y, rowH);
      break;
    case SettingType::Color: {
      settingLabel(p, w - 56.f, rowH, s.label, s.tooltip);
      const ImVec2 a{ p.x + w - 44.f, p.y + 7.f }, b{ p.x + w, p.y + 27.f };
      ImGui::SetCursorScreenPos(a);
      if (ImGui::InvisibleButton("##swatch", { b.x - a.x, b.y - a.y })) ImGui::OpenPopup("##pick");
      const uint32_t c = theme::pastel(s.color);
      block(dl, { a.x + 12.f, a.y + 2.f }, { b.x, b.y - 2.f }, mix(kInk, c | 0xFF000000u, theme::a(c)));
      if (ImGui::IsItemHovered()) dl->AddRect({ a.x + 12.f, a.y + 2.f }, { b.x, b.y - 2.f }, imc(kText), kRound);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 14.f, 10.f });
      if (ImGui::BeginPopup("##pick")) { colorPicker(s); ImGui::EndPopup(); }
      ImGui::PopStyleVar();
      break;
    }
    case SettingType::Str:
      rowH = 64.f;
      settingLabel({ p.x, p.y + 4.f }, w, 24.f, s.label, s.tooltip);
      ImGui::SetCursorScreenPos({ p.x, p.y + 30.f });
      ImGui::SetNextItemWidth(w);
      if (ImGui::InputText("##s", &s.s)) client().scheduleSave();
      sinkLast();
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
  starShape(ImGui::GetWindowDrawList(), { p.x + sz * 0.5f, p.y + sz * 0.5f }, 8.f, m.favorite ? kAccentText : hov ? kText : kFaint, m.favorite);
  if (hov) tooltip(m.favorite ? "Remove from favorites" : "Add to favorites");
  if (clicked) { m.favorite = !m.favorite; client().scheduleSave(); }
  return clicked;
}

// ---------------------------------------------------------------- pages
enum Page { PCombat, PVisual, PMovement, PUtility, PFinder, PFavorites, PHud, PFriends, PMacros, PProfiles, PSettings, PCount };
static const char* kPageNames[PCount] = { "Combat", "Visual", "Movement", "Utility", "Finder", "Favorites", "HUD", "Friends", "Macros", "Profiles", "Settings" };
static const char* kAppearance = "@appearance"; // the menu's own settings, listed on the Settings page

struct HudElement { const char* id; const char* label; };
static const HudElement kHudElements[] = {
  { "hud", "Text HUD" }, { "duel-info", "Duel info" }, { "target-info", "Target info" }, { "radar", "Radar" },
  { "inventory-hud", "Inventory" }, { "prime-chunk-finder", "Prime chunk finder" }, { "player-bypass", "Player bypass" },
  { "base-chance", "Base chance" }, { "find-list", "Find list" }, { "new-chunks", "New chunks" },
};
static const HudElement* hudElement(const std::string& id) {
  for (auto& h : kHudElements) if (id == h.id) return &h;
  return nullptr;
}

static int g_page = PCombat;
static std::string g_sel[PCount];
static bool g_detail = false;    // narrow window: the settings cover the list
static bool g_onlyOn = false;
static int g_doomed = 0;         // macro to delete once its settings are drawn
static bool g_layout = false;    // the HUD layout editor instead of the window
static char g_search[96] = "";
static ImVec2 g_pos{ -1.f, -1.f };  // where it was dragged to; -1: in the middle
static ImVec2 g_drawn{ 0.f, 0.f };  // where it is: a small game window moves it, but only for now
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
    if (page <= PFinder ? m->category == (Category)page : page == PFavorites ? m->favorite : page == PSettings && m->category == Category::Options)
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
    client().notify("Load profiles from the title screen or a local world.", theme::ORANGE);
    return;
  }
  if (!client().switchConfig(name)) client().notify("\"" + name + "\" is damaged. Nothing was changed.", theme::ORANGE);
}

// ---------------------------------------------------------------- module list
static constexpr float kRowH = 46.f;

static bool listRow(const char* id, const std::string& name, const std::string& desc, bool selected, bool bright, float w, float reserve) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::PushID(id);
  bool clicked = ImGui::InvisibleButton("##row", { w - reserve, kRowH - 2.f });
  bool hov = ImGui::IsItemHovered();
  ImGui::PopID();
  if (selected || hov) block(dl, p, { p.x + w, p.y + kRowH - 2.f }, selected ? kRaised : kHover, false);
  const float tw = w - reserve - 18.f;
  bool cut = false, cutName = false;
  const std::string title = fit(g_fStrong, name, tw, &cutName), below = fit(g_fSmall, desc, tw, &cut);
  const float y = desc.empty() ? midY(g_fStrong, p.y, kRowH - 2.f) : p.y + 5.f;
  text(dl, g_fStrong, { p.x + 10.f, y }, bright || selected || hov ? kText : kDim, title.c_str());
  if (!desc.empty()) text(dl, g_fSmall, { p.x + 10.f, p.y + 24.f }, kFaint, below.c_str());
  if ((cut || cutName) && hov && hoverDelay()) tooltip((cutName ? name + (desc.empty() ? "" : "\n" + desc) : desc).c_str());
  return clicked;
}

// the slot at the right end of a row; true when it was clicked
static bool rowSwitch(ImDrawList* dl, ImVec2 p, float w, bool on) {
  ImGui::SetCursorScreenPos({ p.x + w - kBox - 20.f, p.y });
  const bool clicked = ImGui::InvisibleButton("##sw", { kBox + 20.f, kRowH - 2.f });
  drawBox(dl, { p.x + w - kBox - 10.f, p.y + (kRowH - 2.f - kBox) * 0.5f }, on != clicked, ImGui::IsItemHovered());
  return clicked;
}

static void moduleRow(Module& m, float w, bool showCategory) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool on = m.enabled.load();
  const std::string key = m.bindKey ? keys::name(m.bindKey) : "";
  const std::string cat = showCategory ? (m.category == Category::Options ? "Settings" : categoryName(m.category)) : "";
  const float sw = kBox + 20.f, kw = key.empty() ? 0.f : textW(g_fSmall, key.c_str()) + 10.f, cw = cat.empty() ? 0.f : textW(g_fSmall, cat.c_str()) + 12.f;
  const HudElement* he = g_page == PHud && !showCategory ? hudElement(m.id) : nullptr;
  if (listRow(m.id.c_str(), he ? he->label : m.name, m.desc, g_sel[g_page] == m.id, on, w, sw + kw + cw)) {
    g_sel[g_page] = m.id;
    g_detail = true;
  }
  const float ty = midY(g_fSmall, p.y, kRowH - 2.f);
  if (!cat.empty()) text(dl, g_fSmall, { p.x + w - sw - kw - cw + 4.f, ty }, kFaint, cat.c_str());
  if (!key.empty()) text(dl, g_fSmall, { p.x + w - sw - kw + 4.f, ty }, kDim, key.c_str());
  ImGui::PushID(m.id.c_str());
  if (rowSwitch(dl, p, w, on)) client().setModuleEnabled(&m, !on);
  ImGui::PopID();
  rowEnd(p, w, kRowH);
}

static void emptyState(const std::string& title, const std::string& hint, float w) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  text(dl, g_fStrong, { p.x + 10.f, p.y + 12.f }, kText, fit(g_fStrong, title, w - 20.f).c_str());
  float h = paragraph(dl, g_fSmall, { p.x + 10.f, p.y + 36.f }, std::min(w - 24.f, 380.f), kDim, hint);
  rowEnd(p, w, 48.f + h);
}

// ---------------------------------------------------------------- friends and profiles
static bool nameInput(const char* id, const char* hint, const char* action, std::string& buf, float w) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float bw = buttonW(action), h = 28.f, right = p.x + w - 10.f; // in line with the title
  ImGui::SetCursorScreenPos({ p.x + 10.f, p.y });
  ImGui::PushFont(g_fSmall);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 10.f, (h - g_fSmall->FontSize) * 0.5f });
  ImGui::SetNextItemWidth(w - bw - 28.f);
  bool go = ImGui::InputTextWithHint(id, hint, &buf, ImGuiInputTextFlags_EnterReturnsTrue);
  sinkLast();
  ImGui::PopStyleVar();
  ImGui::PopFont();
  go |= button(action, { right - bw, p.y }, bw, h, !trim(buf).empty());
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
    text(dl, g_fStrong, { p.x + 10.f, midY(g_fStrong, p.y, h) }, on ? kText : kDim, fit(g_fStrong, n, w - 130.f).c_str());
    const char* state = on ? "Online" : "Offline";
    text(dl, g_fSmall, { p.x + w - 44.f - textW(g_fSmall, state), midY(g_fSmall, p.y, h) }, on ? kAccentText : kFaint, state);
    if (crossButton("##rm", { p.x + w - 34.f, p.y + 9.f }, 24.f)) { friends.remove(n); friends.save(); }
    if (ImGui::IsItemHovered()) tooltip("Remove friend");
    line(dl, { p.x + 10.f, p.y + h }, { p.x + w - 10.f, p.y + h });
    rowEnd(p, w, h + 2.f);
    ImGui::PopID();
  }
}

static void profilesList(float w) {
  static std::string buf;
  const auto profiles = client().listConfigs();
  if (nameInput("##profile", "Name for a new profile", "Create profile", buf, w)) {
    const std::string name = Client::configName(buf);
    if (name.empty()) client().notify("A profile name needs letters or digits.", theme::ORANGE);
    else if (std::find(profiles.begin(), profiles.end(), name) != profiles.end()) client().notify("There already is a profile \"" + name + "\".", theme::ORANGE);
    else if (!client().saveConfig(name)) client().notify("The profile could not be saved.", theme::ORANGE);
    else { client().currentConfig = name; buf.clear(); }
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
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
    if (active || hov || more) block(dl, p, { p.x + w, p.y + h - 2.f }, active ? kRaised : kHover, false);
    const char* state = active ? "Loaded" : hov ? "Load" : "";
    text(dl, g_fStrong, { p.x + 10.f, midY(g_fStrong, p.y, h - 2.f) }, active || hov ? kText : kDim, fit(g_fStrong, cn, w - 130.f).c_str());
    text(dl, g_fSmall, { p.x + w - 48.f - textW(g_fSmall, state), midY(g_fSmall, p.y, h - 2.f) }, active ? kAccentText : kDim, state);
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
static void heading(const char* title, float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  text(ImGui::GetWindowDrawList(), g_fStrong, { p.x, midY(g_fStrong, p.y, 24.f) }, kText, title);
  rowEnd(p, w, 26.f);
}
static void appearanceRows(float w) {
  Module* o = client().mm().byId("options");
  Setting* hue = o ? o->find("options-gui-hue") : nullptr;
  Setting* tone = o ? o->find("options-gui-tone") : nullptr;
  Setting* base = o ? o->find("options-gui-client-hue") : nullptr;
  Setting* bg = o ? o->find("options-menu-background") : nullptr;
  Setting* blur = o ? o->find("options-menu-blur") : nullptr;
  if (hue && tone && base) {
    // the bar starts with a stretch of plain grey, then every hue
    auto hueAt = [](float x) { const float v = theme::kNoColor + x * (360.f - theme::kNoColor); return v < 0.f ? theme::kNoColor : v; };
    float c = (base->f - theme::kNoColor) / (360.f - theme::kNoColor), t = tone->f / 100.f, h = hue->f / 360.f;
    heading("Client color", w);
    if (colorBar("##base", "Color", c, w, [&](float x) { return theme::surface(200.f, hueAt(x)); })) { base->f = std::round(hueAt(c)); client().scheduleSave(); }
    if (colorBar("##tone", "Black to white", t, w, [](float x) { return theme::surface(x * 255.f); })) { tone->f = std::round(t * 100.f); client().scheduleSave(); }
    heading("Accent color", w);
    if (colorBar("##hue", "Color", h, w, [](float x) { return theme::hueColor(x * 360.f); })) { hue->f = std::round(h * 360.f); client().scheduleSave(); }
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (button("Reset colors", { p.x, p.y + 2.f }, buttonW("Reset colors"), 28.f)) {
      base->f = theme::kNoColor; hue->f = theme::kDefaultHue; tone->f = theme::kDefaultTone;
      client().scheduleSave();
    }
    rowEnd(p, w, 44.f);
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

// ---------------------------------------------------------------- macros
static Macro* pickedMacro(const std::string& id) { // "@macro:3"
  return id.rfind("@macro:", 0) == 0 ? client().macros.find(std::atoi(id.c_str() + 7)) : nullptr;
}
static std::string macroSel(const Macro& m) { return "@macro:" + std::to_string(m.id); }

static std::string stepText(const MacroStep& s) {
  if (s.kind == MacroStep::Wait) return std::to_string(s.wait) + " ms";
  const std::string key = s.key ? keys::name(s.key) : "?";
  return s.kind == MacroStep::Hold ? "hold " + key : s.kind == MacroStep::Release ? "let go " + key : key;
}

static void macroList(float w) {
  auto& macros = client().macros;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (auto& m : macros.list) {
    ImGui::PushID(m.id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string key = m.key ? keys::name(m.key) : "No key";
    const float sw = kBox + 20.f, kw = textW(g_fSmall, key.c_str()) + 10.f;
    std::string steps;
    for (auto& s : m.steps) steps += (steps.empty() ? "" : ", ") + stepText(s);
    if (listRow("##macro", m.name.empty() ? "Unnamed" : m.name, steps.empty() ? "Nothing to press yet" : steps, g_sel[PMacros] == macroSel(m), m.enabled, w, sw + kw)) {
      g_sel[PMacros] = macroSel(m);
      g_detail = true;
    }
    text(dl, g_fSmall, { p.x + w - sw - kw + 4.f, midY(g_fSmall, p.y, kRowH - 2.f) }, m.key ? kDim : kFaint, key.c_str());
    if (rowSwitch(dl, p, w, m.enabled)) { m.enabled = !m.enabled; client().scheduleSave(); }
    rowEnd(p, w, kRowH);
    ImGui::PopID();
  }
  if (macros.list.empty()) emptyState("No macros of your own yet", "Click New macro, choose a key and add what it should press.", w);
  if (Module* m = client().mm().byId("macros")) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    line(dl, { p.x + 10.f, p.y + 8.f }, { p.x + w - 10.f, p.y + 8.f });
    rowEnd(p, w, 18.f);
    moduleRow(*m, w, false);
  }
}

// Two ends on one track, 16 px high. Short times get more room than long ones.
static bool delayTrack(int& lo, int& hi, ImVec2 p, float w) {
  static int grabbed = -1;
  constexpr float kMax = 2000.f;
  auto pos = [&](int ms) { return std::sqrt(std::clamp(ms / kMax, 0.f, 1.f)); };
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##delay", { w, 16.f });
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  bool changed = false;
  const float t = std::clamp((ImGui::GetIO().MousePos.x - p.x - kGrab * 0.5f) / (w - kGrab), 0.f, 1.f);
  if (ImGui::IsItemActivated()) {
    const float a = std::fabs(t - pos(lo)), b = std::fabs(t - pos(hi));
    grabbed = a < b || (a == b && t < pos(lo)) ? 0 : 1;
  }
  if (ImGui::IsItemActive() && grabbed >= 0) {
    const float ms = t * t * kMax;
    const int step = ms < 200.f ? 5 : ms < 1000.f ? 10 : 50, v = (int)std::round(ms / step) * step;
    int& end = grabbed ? hi : lo;
    changed = v != end;
    end = v;
    if (grabbed && lo > hi) lo = hi;
    if (!grabbed && hi < lo) hi = lo;
  }
  drawTrack(ImGui::GetWindowDrawList(), p, w, pos(lo), pos(hi), hot, 2);
  return changed;
}
static std::string delayText(int lo, int hi) {
  return lo == hi ? std::to_string(lo) + " ms" : std::to_string(lo) + " to " + std::to_string(hi) + " ms";
}
static bool delayRange(int& lo, int& hi, float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const std::string val = delayText(lo, hi);
  const float vw = textW(g_fSmall, val.c_str());
  settingLabel(p, w - vw - 12.f, 24.f, "Delay between steps", "Drag both ends. Every delay is picked anew from this range. A step can have its own below.");
  text(ImGui::GetWindowDrawList(), g_fSmall, { p.x + w - vw, midY(g_fSmall, p.y, 24.f) }, kText, val.c_str());
  const bool changed = delayTrack(lo, hi, { p.x, p.y + 24.f }, w);
  rowEnd(p, w, 50.f);
  return changed;
}
// The delay after one step: the macro's until it is dragged here.
static bool stepDelay(const Macro& m, MacroStep& s, float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 26.f, x = p.x + 22.f;
  const bool own = s.ownDelay();
  int lo = own ? s.delayMin : m.delayMin, hi = own ? s.delayMax : m.delayMax;
  const std::string val = "then " + delayText(lo, hi);
  text(ImGui::GetWindowDrawList(), g_fSmall, { p.x + w - 28.f - textW(g_fSmall, val.c_str()), midY(g_fSmall, p.y, h) }, own ? kText : kFaint, val.c_str());
  bool changed = delayTrack(lo, hi, { x, p.y + 4.f }, w - 22.f - 28.f - 138.f);
  if (changed) { s.delayMin = lo; s.delayMax = hi; }
  if (!ImGui::IsItemActive() && hoverDelay()) tooltip(own ? "Delay after this step" : "Delay after this step. Drag to give it its own, until then it is the one above.");
  if (own) {
    if (crossButton("##same", { p.x + w - 22.f, p.y + 2.f }, 22.f)) { s.delayMin = s.delayMax = -1; changed = true; }
    if (hoverDelay()) tooltip("Back to the delay above");
  }
  rowEnd(p, w, h + 6.f);
  return changed;
}

static void section(const char* title, float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  line(ImGui::GetWindowDrawList(), { p.x, p.y + 8.f }, { p.x + w, p.y + 8.f });
  text(ImGui::GetWindowDrawList(), g_fStrong, { p.x, p.y + 18.f }, kText, title);
  rowEnd(p, w, 42.f);
}

static bool field(const char* id, const char* hint, std::string& value, ImVec2 p, float w) {
  ImGui::SetCursorScreenPos(p);
  ImGui::SetNextItemWidth(w);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 8.f, (kField - g_fSmall->FontSize) * 0.5f });
  const bool changed = ImGui::InputTextWithHint(id, hint, &value);
  sinkLast();
  ImGui::PopStyleVar();
  return changed;
}

static std::string itemInSlot(int slot) {
  if (slot < 0 || slot > 8) return "";
  const ItemStackInfo& s = client().snap().self.hotbar[slot];
  return s.empty ? "" : itemPath(s.itemName);
}

static void macroEditor(Macro& m, float w) {
  static const std::vector<std::string> kKinds = { "Press", "Hold", "Let go", "Wait" };
  static const std::vector<std::string> kSlots = { "Slot 1", "Slot 2", "Slot 3", "Slot 4", "Slot 5", "Slot 6", "Slot 7", "Slot 8", "Slot 9", "Any slot" };
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool changed = false;
  ImGui::PushFont(g_fSmall);

  ImVec2 p = ImGui::GetCursorScreenPos();
  settingLabel(p, 60.f, kSetRow, "Name", "");
  changed |= field("##name", "Name", m.name, { p.x + 64.f, p.y + 5.f }, w - 64.f);
  rowEnd(p, w, kSetRow);
  p = ImGui::GetCursorScreenPos();
  if (ImGui::InvisibleButton("##repeat", { w, 30.f })) { m.repeat = !m.repeat; changed = true; }
  const bool hov = ImGui::IsItemHovered();
  settingLabel({ p.x + kBox + 10.f, p.y }, w - kBox - 10.f, 30.f, "Repeat while the key is held", "");
  drawBox(dl, { p.x, p.y + (30.f - kBox) * 0.5f }, m.repeat, hov);
  rowEnd(p, w, 34.f);
  changed |= delayRange(m.delayMin, m.delayMax, w);

  section("Steps", w);
  int drop = -1, up = -1;
  for (int i = 0; i < (int)m.steps.size(); i++) {
    MacroStep& s = m.steps[i];
    ImGui::PushID(i);
    p = ImGui::GetCursorScreenPos();
    const float h = 32.f, right = p.x + w - 50.f;
    text(dl, g_fSmall, { p.x, midY(g_fSmall, p.y, h) }, kFaint, std::to_string(i + 1).c_str());
    if (int k = dropdown("##kind", kKinds, s.kind, { p.x + 22.f, p.y + 3.f }, 84.f); k >= 0) { s.kind = k; changed = true; }
    if (s.kind == MacroStep::Wait) {
      ImGui::SetCursorScreenPos({ right - 100.f, p.y + 3.f });
      ImGui::SetNextItemWidth(74.f);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 8.f, (kField - g_fSmall->FontSize) * 0.5f });
      if (ImGui::InputInt("##ms", &s.wait, 0, 0)) { s.wait = std::clamp(s.wait, 0, 60000); changed = true; }
      sinkLast();
      ImGui::PopStyleVar();
      text(dl, g_fSmall, { right - 20.f, midY(g_fSmall, p.y, h) }, kDim, "ms");
    } else keyControl("step:" + std::to_string(m.id) + "/" + std::to_string(i), &s.key, right, p.y, h);
    ImGui::SetCursorScreenPos({ p.x + w - 46.f, p.y + 5.f });
    if (i && ImGui::InvisibleButton("##up", { 22.f, 22.f })) up = i;
    if (i) {
      const bool hot = ImGui::IsItemHovered();
      const ImVec2 c{ p.x + w - 35.f, p.y + 16.f };
      const ImVec2 v[3] = { { c.x - 3.5f, c.y + 2.f }, { c.x, c.y - 2.f }, { c.x + 3.5f, c.y + 2.f } };
      dl->AddPolyline(v, 3, imc(hot ? kText : kFaint), 0, 1.6f);
      if (hot) tooltip("Move up");
    }
    if (crossButton("##del", { p.x + w - 22.f, p.y + 5.f }, 22.f)) drop = i;
    rowEnd(p, w, h);
    if (s.kind != MacroStep::Wait) changed |= stepDelay(m, s, w);
    ImGui::PopID();
  }
  if (up > 0) { std::swap(m.steps[up], m.steps[up - 1]); changed = true; g_captureTarget.clear(); }
  if (drop >= 0) { m.steps.erase(m.steps.begin() + drop); changed = true; g_captureTarget.clear(); }
  p = ImGui::GetCursorScreenPos();
  float x = p.x;
  auto addStep = [&](const char* label, MacroStep s) {
    const float bw = textW(g_fSmall, label) + 16.f;
    if (button(label, { x, p.y + 4.f }, bw, kField) && m.steps.size() < 64) {
      m.steps.push_back(s);
      changed = true;
      if (!s.key && s.kind == MacroStep::Press) { // listens for the key straight away
        g_captureTarget = "step:" + std::to_string(m.id) + "/" + std::to_string(m.steps.size() - 1);
        g_captureSeq = client().keySeq.load();
      }
    }
    x += bw + 6.f;
  };
  addStep("Add key", { MacroStep::Press, 0 });
  addStep("Left click", { MacroStep::Press, keys::K_MOUSE_LEFT });
  addStep("Right click", { MacroStep::Press, keys::K_MOUSE_RIGHT });
  addStep("Wait", { MacroStep::Wait, 0, 500 });
  rowEnd(p, w, kField + 12.f);

  section("Only if the hotbar has", w);
  drop = -1;
  for (int i = 0; i < (int)m.conditions.size(); i++) {
    MacroCondition& c = m.conditions[i];
    ImGui::PushID(1000 + i);
    p = ImGui::GetCursorScreenPos();
    if (int k = dropdown("##slot", kSlots, c.slot, { p.x, p.y + 3.f }, 88.f); k >= 0) {
      const std::string now = itemInSlot(k);
      if (!now.empty() && (c.item.empty() || c.item == itemInSlot(c.slot))) c.item = now; // follows, unless typed by hand
      c.slot = k;
      changed = true;
    }
    changed |= field("##item", "ender_pearl", c.item, { p.x + 94.f, p.y + 3.f }, w - 94.f - 46.f);
    // a block lights up while it is true
    Macro one;
    one.conditions = { c };
    const ImVec2 l{ p.x + w - 37.f, p.y + 11.f };
    if (macroAllowed(one, client().snap().self)) dl->AddRectFilled(l, { l.x + 10.f, l.y + 10.f }, imc(kAccentText));
    else dl->AddRect(l, { l.x + 10.f, l.y + 10.f }, imc(kFaint));
    ImGui::SetCursorScreenPos({ p.x + w - 42.f, p.y + 6.f });
    ImGui::Dummy({ kBox, kBox });
    if (hoverDelay()) tooltip("Lights up while this is the case. Item names as in /give, or \"empty\" for an empty slot.");
    if (crossButton("##del", { p.x + w - 22.f, p.y + 5.f }, 22.f)) drop = i;
    rowEnd(p, w, 32.f);
    ImGui::PopID();
  }
  if (drop >= 0) { m.conditions.erase(m.conditions.begin() + drop); changed = true; }
  p = ImGui::GetCursorScreenPos();
  if (button("Add item", { p.x, p.y + 4.f }, buttonW("Add item"), kField) && m.conditions.size() < 64) {
    const int slot = std::clamp(client().snap().self.hotbarIndex, 0, 8);
    m.conditions.push_back({ slot, itemInSlot(slot) });
    changed = true;
  }
  if (ImGui::IsItemHovered() && hoverDelay()) tooltip("Starts with the item in your hand");
  rowEnd(p, w, kField + 14.f);

  p = ImGui::GetCursorScreenPos();
  line(dl, { p.x, p.y + 4.f }, { p.x + w, p.y + 4.f });
  const float th = paragraph(dl, g_fSmall, { p.x, p.y + 14.f }, w, kDim, "Macros stop as soon as a chest, your inventory, the chat or this menu is open.");
  if (button("Delete macro", { p.x, p.y + th + 24.f }, buttonW("Delete macro"), kField)) { g_doomed = m.id; g_captureTarget.clear(); }
  rowEnd(p, w, th + 24.f + kField + 6.f);
  ImGui::PopFont();
  if (changed) client().scheduleSave();
}

#ifdef GRINCH_TRACE
static float g_debugScroll = -1.f, g_debugScrollMax = 0.f;
void debugSelect(const std::string& id) {
  if (Module* m = client().mm().byId(id.c_str())) {
    g_page = id == "friends" ? PFriends : id == "macros" ? PMacros : m->category == Category::Options ? PSettings : (int)m->category;
    g_sel[g_page] = id;
    g_debugScroll = 0.f;
    g_detail = true;
    client().setMenuOpen(true);
  }
}
float debugScroll(float y) { g_debugScroll = y; return g_debugScrollMax; }
#endif
static void drawInspector(ImVec2 p, float w, float h, const std::string& id, bool back) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  Module* m = client().mm().byId(id.c_str());
  const bool appearance = id == kAppearance;
  Macro* macro = pickedMacro(id);
  if (!m && !appearance && !macro) return;
  const float x = p.x + kPad, cw = w - kPad * 2.f;
  float y = p.y + 16.f;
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
  std::string title = macro ? (macro->name.empty() ? "Unnamed" : macro->name) : appearance ? "Appearance" : m->id == "friends" ? "Friend settings" : g_page == PHud && he ? he->label : m->name;
  text(dl, g_fTitle, { x, y }, kText, fit(g_fTitle, title, cw - (m && !own ? 34.f : 0.f)).c_str());
  ImGui::PushID(id.c_str());
  if (m && !own) starButton(*m, { x + cw - 26.f, y }, 28.f);
  y += 30.f;
  if (m && !m->desc.empty()) y += paragraph(dl, g_fSmall, { x, y }, cw, kDim, m->desc) + 6.f;
  y += 6.f;
  if (m || macro) {
    ImGui::PushFont(g_fSmall);
    const bool on = macro ? macro->enabled : m->enabled.load();
    ImGui::SetCursorScreenPos({ x, y });
    if (ImGui::InvisibleButton("##on", { cw, 32.f })) {
      if (macro) { macro->enabled = !on; client().scheduleSave(); }
      else client().setModuleEnabled(m, !on);
    }
    drawBox(dl, { x + cw - kBox, y + (32.f - kBox) * 0.5f }, on, ImGui::IsItemHovered());
    text(dl, g_fSmall, { x, midY(g_fSmall, y, 32.f) }, kText, "Enabled");
    y += 32.f;
    text(dl, g_fSmall, { x, midY(g_fSmall, y, kSetRow) }, kText, macro ? "Start with" : "Toggle key");
    if (macro) keyControl("macro:" + std::to_string(macro->id), &macro->key, x + cw, y, kSetRow);
    else keyControl("bind:" + m->id, &m->bindKey, x + cw, y, kSetRow);
    ImGui::PopFont();
    y += kSetRow + 6.f;
  }
  line(dl, { x, y }, { x + cw, y });
  y += 10.f;
  ImGui::SetCursorScreenPos({ x, y });
  ImGui::BeginChild("##settings", { cw + 14.f, p.y + h - y - 12.f });
#ifdef GRINCH_TRACE
  if (g_debugScroll >= 0.f) { ImGui::SetScrollY(g_debugScroll); g_debugScroll = -1.f; }
  g_debugScrollMax = ImGui::GetScrollMaxY();
#endif
  if (macro) macroEditor(*macro, cw);
  else if (appearance) appearanceRows(cw);
  else {
    bool any = false;
    for (auto& s : m->settings) {
      if (s.id == "options-gui-client-hue" || s.id == "options-gui-hue" || s.id == "options-gui-tone" || s.id == "options-menu-background" || s.id == "options-menu-blur") continue; // on the Appearance page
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
  if (g_doomed) { client().macros.remove(g_doomed); g_doomed = 0; g_detail = false; client().scheduleSave(); }
}

// ---------------------------------------------------------------- window
static void dragWindow(const char* id, ImVec2 p, ImVec2 size) {
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton(id, { std::max(1.f, size.x), std::max(1.f, size.y) });
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.f)) {
    g_pos = { std::max(0.f, g_drawn.x + ImGui::GetIO().MouseDelta.x), std::max(0.f, g_drawn.y + ImGui::GetIO().MouseDelta.y) };
    g_drawn = g_pos;
  }
}

// "On" also keeps a row that was switched off just now, but does not start with one.
static void keepOnlyOn() {
  if (!g_onlyOn || g_page >= PFavorites) return;
  if (Module* m = client().mm().byId(g_sel[g_page].c_str()); m && !m->enabled.load()) g_sel[g_page].clear();
}

static void drawRail(ImVec2 p, float w, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dragWindow("##drag", p, { w, 58.f });
  text(dl, g_fTitle, { p.x + 20.f, midY(g_fTitle, p.y + 12.f, 34.f) }, kText, branding::name);

  int on[4] = {};
  for (auto& m : client().mm().modules)
    if (m->enabled.load() && (int)m->category < 4 && m->id != "macros") on[(int)m->category]++;
  const float rowH = std::min(32.f, (h - 58.f - 32.f - 44.f) / PCount);
  float y = p.y + 58.f;
  for (int i = 0; i < PCount; i++) {
    if (i == PFavorites || i == PFriends) { y += 14.f; }
    ImVec2 a{ p.x + 10.f, y }, b{ p.x + w - 10.f, y + rowH - 2.f };
    ImGui::SetCursorScreenPos(a);
    if (ImGui::InvisibleButton(kPageNames[i], { b.x - a.x, b.y - a.y })) { g_page = i; g_detail = false; g_search[0] = 0; ImGui::ClearActiveID(); keepOnlyOn(); }
    const bool hov = ImGui::IsItemHovered(), sel = g_page == i && !g_search[0];
    if (sel || hov) block(dl, a, b, sel ? kRaised : kHover, false);
    ImFont* f = sel ? g_fStrong : g_fMain;
    text(dl, f, { a.x + 10.f, midY(f, a.y, rowH - 2.f) }, sel || hov ? kText : kDim, kPageNames[i]);
    if (i < 4 && on[i]) {
      const std::string n = std::to_string(on[i]);
      text(dl, g_fSmall, { b.x - 10.f - textW(g_fSmall, n.c_str()), midY(g_fSmall, a.y, rowH - 2.f) }, kAccentText, n.c_str());
    }
    y += rowH;
  }
  char fps[16];
  snprintf(fps, sizeof(fps), "%d fps", client().fps);
  const float fw = textW(g_fSmall, fps), fy = midY(g_fSmall, p.y + h - 44.f, 36.f);
  text(dl, g_fSmall, { p.x + w - 20.f - fw, fy }, kFaint, fps);
  text(dl, g_fSmall, { p.x + 20.f, fy }, kFaint, fit(g_fSmall, client().currentConfig, w - 52.f - fw).c_str());
}

static void searchBox(ImVec2 p, float w, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::PushFont(g_fSmall);
  // the text gets the room between the icon and the cross, a long one would run under both
  const bool icon = ImGui::InvisibleButton("##icon", { 28.f, h });
  dl->AddRectFilled(p, { p.x + w, p.y + h }, imc(kInk), kRound);
  ImGui::SetCursorScreenPos({ p.x + 28.f, p.y });
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 4.f, (h - g_fSmall->FontSize) * 0.5f });
  ImGui::SetNextItemWidth(w - 28.f - (g_search[0] ? 28.f : 2.f));
  if (icon || ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) ImGui::SetKeyboardFocusHere();
  ImGui::InputTextWithHint("##search", "Search modules", g_search, sizeof(g_search));
  dl->AddRect(p, { p.x + w, p.y + h }, imc(ImGui::IsItemActive() ? kDim : kLine), kRound);
  ImGui::PopStyleVar();
  ImGui::PopFont();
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
  const float x = p.x + kPad, right = p.x + w - kPad, top = p.y + 16.f, ch = 28.f;
  const bool macros = q.empty() && g_page == PMacros;
  const bool modulePage = !q.empty() || g_page <= PHud || g_page == PSettings;
  const char* title = q.empty() ? kPageNames[g_page] : "Search";
  text(dl, g_fTitle, { x, midY(g_fTitle, top, ch) }, kText, title);
  const float titleR = x + textW(g_fTitle, title) + 16.f;
  float r = right;
  if (macros) {
    const float bw = buttonW("New macro");
    r -= bw;
    if (button("New macro", { r, top }, bw, ch, true) && client().macros.list.size() < 64) {
      g_sel[PMacros] = macroSel(client().macros.add());
      g_detail = true;
      client().scheduleSave();
    }
  } else if (modulePage) {
    const float sw = std::min(190.f, right - titleR - 110.f);
    r -= sw;
    searchBox({ r, top }, sw, ch);
    r -= 8.f;
    if (q.empty() && g_page == PHud) {
      const float bw = buttonW("Edit layout");
      if (button("Edit layout", { r - bw, top }, bw, ch)) g_layout = true;
      r -= bw;
    } else if (q.empty() && g_page < PFavorites) {
      int k = segments("##filter", { "All", "On" }, g_onlyOn ? 1 : 0, { r - 92.f, top }, 92.f, ch);
      if (k >= 0) { g_onlyOn = k == 1; keepOnlyOn(); }
      r -= 92.f;
    }
  }
  dragWindow("##drag2", p, { w, 13.f });
  dragWindow("##drag3", { p.x, top }, { r - p.x - 8.f, ch });

  const ImVec2 a{ x - 10.f, top + ch + 12.f }, b{ right + 10.f, p.y + h - 10.f }; // the text of the rows lines up with the title
  ImGui::SetCursorScreenPos(a);
  ImGui::PushID(q.empty() ? g_page : PCount);
  ImGui::BeginChild("##list", { b.x - a.x + 6.f, b.y - a.y });
  const float lw = b.x - a.x;
  if (macros) macroList(lw);
  else if (!modulePage) {
    if (g_page == PFriends) friendsList(lw);
    if (g_page == PProfiles) profilesList(lw);
  } else {
    if (g_page == PSettings && q.empty()) {
      ImVec2 at = ImGui::GetCursorScreenPos();
      if (listRow(kAppearance, "Appearance", "Colors, background and menu key", g_sel[PSettings] == kAppearance, true, lw, 0.f)) { g_sel[PSettings] = kAppearance; g_detail = true; }
      rowEnd(at, lw, kRowH);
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
  const float W = std::floor(std::min(1060.f, disp.x - 24.f)), H = std::floor(std::min(680.f, disp.y - 24.f));
  if (W < 1.f || H < 1.f) return; // minimized
  g_drawn = g_pos.x < 0.f ? ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f) : g_pos;
  g_drawn = { std::floor(std::clamp(g_drawn.x, 0.f, disp.x - W)), std::floor(std::clamp(g_drawn.y, 0.f, disp.y - H)) };
  const bool wide = W >= 800.f;
  const float railW = W >= 900.f ? 172.f : 148.f;

  ImGui::SetNextWindowPos(g_drawn, ImGuiCond_Always);
  ImGui::SetNextWindowSize({ W, H }, ImGuiCond_Always);
  ImGui::Begin("##menu", nullptr, kBare);
  ImVec2 p = ImGui::GetWindowPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled({ p.x + 1.f, p.y + 1.f }, { p.x + railW, p.y + H - 1.f }, imc(kRail), kWinRound, ImDrawFlags_RoundCornersLeft);
  drawRail(p, railW, H);
  const ImVec2 body{ p.x + railW, p.y };
  const float bodyW = W - railW;

  std::string q = lower(trim(g_search));
  std::vector<Module*> mods = pageModules(g_page, q);
  if (g_onlyOn && q.empty() && g_page < PFavorites)
    mods.erase(std::remove_if(mods.begin(), mods.end(), [&](Module* m) { return !m->enabled.load() && m->id != g_sel[g_page]; }), mods.end());
  std::string& sel = g_sel[g_page];
  if (g_page == PFriends) sel = "friends";
  else if (g_page == PMacros && q.empty()) {
    if (sel != "macros" && !pickedMacro(sel)) sel = client().macros.list.empty() ? "macros" : macroSel(client().macros.list[0]);
  }
  else if (g_page == PSettings && sel.empty()) sel = kAppearance;
  else if (sel != kAppearance && !mods.empty() && std::none_of(mods.begin(), mods.end(), [&](Module* m) { return m->id == sel; })) sel = mods[0]->id;
  const bool hasSel = g_page != PProfiles && (sel == kAppearance || g_page == PFriends || g_page == PMacros || !mods.empty() || !q.empty()) && !sel.empty();

  if (wide && (hasSel || (g_onlyOn && g_page < PFavorites))) { // an empty "On" list keeps its place, or All would jump away from the mouse
    const float iw = std::min(360.f, std::floor(W * 0.40f));
    drawList(body, bodyW - iw, H, mods, q);
    line(dl, { p.x + W - iw, p.y + 1.f }, { p.x + W - iw, p.y + H - 1.f });
    if (hasSel) drawInspector({ p.x + W - iw, p.y }, iw, H, sel, false);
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
    dl->AddRect(elem, { elem.x + m->hudW, elem.y + h }, imc(dragHot ? kAccent : 0xFFFFFFFF), 0.f, 0, dragHot ? 1.5f : 1.f);
    block(dl, { wx, barY }, { wx + w, barY + kHudBar }, kRaised);
    ImGui::PushFont(g_fSmall);
    text(dl, g_fSmall, { wx + 12.f, midY(g_fSmall, barY, kHudBar) }, kText, he.label);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos({ wx + w - 56.f, barY });
    if (ImGui::InvisibleButton("##pin", { 28.f, kHudBar })) { m->hudPinned = !m->hudPinned; client().scheduleSave(); }
    bool pinHot = ImGui::IsItemHovered();
    pinIcon(dl, { wx + w - 42.f, barY + kHudBar * 0.5f }, m->hudPinned ? kText : kFaint);
    if (pinHot) tooltip(m->hudPinned ? "Shown while you play. Click to only show it here" : "Only shown here. Click to show it while you play");
    ImGui::SetCursorScreenPos({ wx + w - 28.f, barY });
    if (ImGui::InvisibleButton("##dots", { 28.f, kHudBar })) ImGui::OpenPopup("##modsettings");
    dots(dl, { wx + w - 14.f, barY + kHudBar * 0.5f }, ImGui::IsItemHovered() ? kText : kDim);
    modulePopup(*m, he.label);
    ImGui::End();
  }
}

static void drawLayout() {
  drawHudHandles();
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  bool any = false;
  for (auto& he : kHudElements) if (Module* m = client().mm().byId(he.id)) any |= m->enabled.load();
  const char* hint = any ? "Drag HUD elements into place" : "Nothing to move yet: switch on an element on the HUD page";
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
  j["hue"] = theme::liveHue; // Grinch.exe takes its colors from here
  j["tone"] = theme::liveTone;
  j["client"] = theme::liveClientHue;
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
  g_saved = data;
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
  if (!open) { g_captureTarget.clear(); client().menuTyping = false; }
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
  client().menuTyping = open && ImGui::GetIO().WantTextInput;
  if (open) stateSave();
}

} // namespace grinch::internal::menu
