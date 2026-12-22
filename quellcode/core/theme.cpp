// Shared ImGui theme (see theme_ui.h).
#include "core/theme_ui.h"
#include "core/theme.h"
#include "core/util.h"
#include <filesystem>
#include <unordered_map>

namespace grinch::theme {

static ImVec4 cv(uint32_t argb) {
  return ImVec4(theme::r(argb), theme::g(argb), theme::b(argb), theme::a(argb));
}

namespace {

// Lower-cased file name -> full path for every font file in the usual Linux font directories.
const std::unordered_map<std::string, std::string>& fontIndex() {
  static const std::unordered_map<std::string, std::string> index = [] {
    namespace fs = std::filesystem;
    std::unordered_map<std::string, std::string> out;
    std::vector<fs::path> roots = { "/usr/share/fonts", "/usr/local/share/fonts" };
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) roots.push_back(fs::path(xdg) / "fonts");
    if (const char* home = std::getenv("HOME"); home && *home) {
      roots.push_back(fs::path(home) / ".local" / "share" / "fonts");
      roots.push_back(fs::path(home) / ".fonts");
    }
    size_t budget = 60000; // never stall the render thread on an absurd font tree
    for (const auto& root : roots) {
      std::error_code ec;
      if (!fs::is_directory(root, ec)) continue;
      fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
      for (; !ec && it != end && budget; it.increment(ec), --budget) {
        std::error_code fe;
        if (!it->is_regular_file(fe)) continue;
        std::string ext = lower(it->path().extension().string());
        if (ext != ".ttf" && ext != ".otf") continue;
        out.emplace(lower(it->path().filename().string()), it->path().string());
      }
    }
    return out;
  }();
  return index;
}

// Preferred font files per weight, best first (lower case). Weights fall back to the
// regular list so something always loads when only one family is installed.
const std::vector<std::string>& candidates(FontWeight w) {
  static const std::vector<std::string> regular = {
    "inter-regular.ttf", "inter[opsz,wght].ttf", "inter.ttf", "interdisplay-regular.ttf",
    "notosans-regular.ttf", "notosans[wdth,wght].ttf", "dejavusans.ttf",
    "liberationsans-regular.ttf", "adwaitasans-regular.ttf", "cantarell-regular.otf",
    "ubuntu-r.ttf", "roboto-regular.ttf", "opensans-regular.ttf" };
  static const std::vector<std::string> semibold = {
    "inter-semibold.ttf", "notosans-semibold.ttf", "notosans-medium.ttf",
    "dejavusans-bold.ttf", "liberationsans-bold.ttf", "ubuntu-b.ttf", "roboto-medium.ttf" };
  static const std::vector<std::string> bold = {
    "inter-bold.ttf", "notosans-bold.ttf", "dejavusans-bold.ttf",
    "liberationsans-bold.ttf", "ubuntu-b.ttf", "roboto-bold.ttf" };
  switch (w) {
    case FontWeight::Semibold: return semibold;
    case FontWeight::Bold: return bold;
    default: return regular;
  }
}

} // namespace

ImFont* loadSystemFont(FontWeight weight, float size, const ImFontConfig* config) {
  const auto& index = fontIndex();
  auto tryList = [&](const std::vector<std::string>& names) -> ImFont* {
    for (const auto& name : names) {
      auto it = index.find(name);
      if (it == index.end()) continue;
      if (ImFont* f = ImGui::GetIO().Fonts->AddFontFromFileTTF(it->second.c_str(), size, config)) return f;
    }
    return nullptr;
  };
  if (ImFont* f = tryList(candidates(weight))) return f;
  return weight == FontWeight::Regular ? nullptr : tryList(candidates(FontWeight::Regular));
}

Fonts applyImGui() {
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr; // no imgui.ini on disk (zero artifacts)
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.MouseDrawCursor = false;

  Fonts f;
  f.main = loadSystemFont(FontWeight::Regular, 17.f);
  f.bold = loadSystemFont(FontWeight::Bold, 18.f);
  f.small = loadSystemFont(FontWeight::Regular, 14.f);
  if (!f.main) f.main = ImGui::GetIO().Fonts->AddFontDefault();
  if (!f.bold) f.bold = f.main;
  if (!f.small) f.small = f.main;

  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = 18.f; st.ChildRounding = 14.f; st.FrameRounding = 10.f;
  st.PopupRounding = 12.f; st.GrabRounding = 8.f; st.ScrollbarRounding = 10.f;
  st.WindowBorderSize = 0.f; st.ChildBorderSize = 0.f; st.FrameBorderSize = 0.f; st.PopupBorderSize = 0.f;
  st.WindowPadding = { 20.f, 18.f }; st.FramePadding = { 12.f, 8.f };
  st.ItemSpacing = { 10.f, 10.f }; st.ItemInnerSpacing = { 10.f, 6.f };
  st.ScrollbarSize = 12.f; st.GrabMinSize = 10.f;

  st.Colors[ImGuiCol_Text] = cv(theme::TEXT);
  st.Colors[ImGuiCol_TextDisabled] = cv(theme::TEXT_DIM);
  st.Colors[ImGuiCol_WindowBg] = cv(0xF21B1B1E);
  st.Colors[ImGuiCol_PopupBg] = cv(0xF21B1B1E);
  st.Colors[ImGuiCol_Border] = cv(0x50C131DA);
  st.Colors[ImGuiCol_FrameBg] = cv(0xFF232323);
  st.Colors[ImGuiCol_FrameBgHovered] = cv(0xFF2C2C33);
  st.Colors[ImGuiCol_FrameBgActive] = cv(0xFF32323B);
  st.Colors[ImGuiCol_TitleBg] = cv(0xFF1B1B1E);
  st.Colors[ImGuiCol_TitleBgActive] = cv(0xFF1B1B1E);
  st.Colors[ImGuiCol_Button] = cv(0xFF232323);
  st.Colors[ImGuiCol_ButtonHovered] = cv(0xFF2A2A33);
  st.Colors[ImGuiCol_ButtonActive] = cv(0xFF9510AC);
  st.Colors[ImGuiCol_Header] = cv(0x00FFFFFF);
  st.Colors[ImGuiCol_HeaderHovered] = cv(0x22C131DA);
  st.Colors[ImGuiCol_HeaderActive] = cv(0x3AC131DA);
  st.Colors[ImGuiCol_SliderGrab] = cv(theme::ACCENT);
  st.Colors[ImGuiCol_SliderGrabActive] = cv(theme::ACCENT_B);
  st.Colors[ImGuiCol_CheckMark] = cv(theme::ACCENT);
  st.Colors[ImGuiCol_ScrollbarBg] = cv(0x00111111);
  st.Colors[ImGuiCol_ScrollbarGrab] = cv(0x55555555);
  st.Colors[ImGuiCol_ScrollbarGrabHovered] = cv(0x88888888);
  st.Colors[ImGuiCol_ScrollbarGrabActive] = cv(theme::ACCENT);
  st.Colors[ImGuiCol_ResizeGrip] = cv(0x00000000);
  st.Colors[ImGuiCol_Tab] = cv(0xFF232323);
  st.Colors[ImGuiCol_TabHovered] = cv(0xFF2A2A33);
  st.Colors[ImGuiCol_TabActive] = cv(0xFF9510AC);
  return f;
}

} // namespace grinch::theme
