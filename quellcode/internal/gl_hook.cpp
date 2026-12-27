// GRINCH in-process presenter (Linux). The Fabric render callback runs this with the game's
// OpenGL context current, right before GLFW swaps buffers.
//   init-once (jvm + mc + imgui + glfw input chain + client)
//   -> mc::frameBegin (JNI local frame) -> drain game-thread queue
//   -> ImGui NewFrame -> menu widgets -> client().frame (snapshot + behaviors + draw2D)
//   -> mc::frameEnd -> backdrop blur -> ImGui render.
#include "internal/internal.h"
#include "internal/blur.h"
#include "internal/trace.h"
#include "internal/glfw_api.h"
#include "core/client.h"
#include "core/interop/mcapi.h"
#include "core/theme.h"

#include <GL/gl.h>
#include <thread>
#include "imgui.h"
#include "backends/imgui_impl_opengl3.h"

using GL3WGetProcAddressProc = void (*(*)(const char*))();
extern GL3WGetProcAddressProc grinch_gl_loader;

namespace grinch::internal {

bool g_ready = false;
void* g_window = nullptr;

InternalGame& gameAdapter() {
#ifdef GRINCH_TRACE
  return trace::game();
#else
  static InternalGame game;
  return game;
#endif
}

static int g_tries = 0;
static bool g_failed = false;
static std::thread::id g_renderThread;
static bool g_haveRenderThread = false;
static uint64_t g_initStarted = 0;

bool acceptsInput() {
  return g_ready && g_haveRenderThread && std::this_thread::get_id() == g_renderThread;
}

// ---------------------------------------------------------------- draw list bridge
// DrawList colors are 0xAARRGGBB; ImGui wants 0xAABBGGRR (theme::abgr converts).
// Everything the modules draw goes through here, so this is where all of it becomes pastel.
static ImU32 color(uint32_t c) { return theme::abgr(theme::pastel(c)); }
static DrawList makeDrawList(ImDrawList* bg) {
  DrawList dl;
  dl.triangleFilled = [bg](Vec2 a, Vec2 b, Vec2 c, uint32_t col) {
    bg->AddTriangleFilled({a.x, a.y}, {b.x, b.y}, {c.x, c.y}, color(col));
  };
  dl.line = [bg](Vec2 a, Vec2 b, uint32_t c, float th) {
    bg->AddLine({ a.x, a.y }, { b.x, b.y }, color(c), th);
  };
  dl.rectFilled = [bg](Vec2 tl, Vec2 br, uint32_t c, float r) {
    bg->AddRectFilled({ tl.x, tl.y }, { br.x, br.y }, color(c), r);
  };
  dl.rectOutline = [bg](Vec2 tl, Vec2 br, uint32_t c, float th, float r) {
    bg->AddRect({ tl.x, tl.y }, { br.x, br.y }, color(c), r, 0, th);
  };
  dl.circle = [bg](Vec2 ct, float rad, uint32_t c, int seg, float th) {
    bg->AddCircle({ ct.x, ct.y }, rad, color(c), seg, th);
  };
  dl.circleFilled = [bg](Vec2 ct, float rad, uint32_t c, uint32_t lc, int seg) {
    bg->AddCircleFilled({ ct.x, ct.y }, rad, color(c), seg);
    if (lc) bg->AddCircle({ ct.x, ct.y }, rad, color(lc), seg, 1.f);
  };
  dl.text = [bg](Vec2 pos, const std::string& t, uint32_t c, float size) {
    bg->AddText(ImGui::GetFont(), size, { pos.x, pos.y }, color(c), t.c_str());
  };
  dl.textSize = [](const std::string& t, float size) {
    ImVec2 s = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, -1.f, t.c_str());
    return Vec2(s.x, s.y);
  };
  dl.bezier = [bg](Vec2 a, Vec2 c, Vec2 b, uint32_t col, float th) {
    bg->AddBezierCubic({ a.x, a.y }, { c.x, c.y }, { c.x, c.y }, { b.x, b.y }, color(col), th);
  };
  return dl;
}

// ---------------------------------------------------------------- init
static void ensureInit() {
  if (g_ready || g_failed) return;
  ++g_tries;
  if (!g_initStarted) g_initStarted = nowMs();
  if (g_tries == 1) dlogf("internal: first frame, starting init");
  if (nowMs() - g_initStarted > 180000) { g_failed = true; dlogf("internal: init gave up after 180s (tries=%d)", g_tries); return; }
  if (!mc::init() || !mc::ready()) {
    if (g_tries == 1 || g_tries % 300 == 0) dlogf("internal: waiting for Minecraft adapter (try %d)", g_tries);
    return;
  }
  void* window = glfw::api.getCurrentContext ? glfw::api.getCurrentContext() : nullptr;
  if (!window) { if (g_tries % 300 == 0) dlogf("internal: no current GLFW context yet"); return; }
  dlogf("internal: adapter ready, window=%p, creating ImGui", window);
  g_renderThread = std::this_thread::get_id();
  g_haveRenderThread = true;
  g_window = window;

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  int ww = 0, wh = 0, fw = 0, fh = 0;
  glfw::api.getWindowSize(window, &ww, &wh);
  glfw::api.getFramebufferSize(window, &fw, &fh);
  menu::applyTheme(ww > 0 && fw > ww ? (float)fw / (float)ww : 1.f);
  const bool inputReady = initInputPlatform(window);
  grinch_gl_loader = reinterpret_cast<GL3WGetProcAddressProc>(glfw::api.getProcAddress);
  const bool rendererReady = inputReady && ImGui_ImplOpenGL3_Init();
  if (!rendererReady) {
    dlogf("internal: presenter initialization failed (input=%d renderer=%d)", (int)inputReady, (int)rendererReady);
    ImGui::DestroyContext();
    g_window = nullptr;
    g_haveRenderThread = false;
    g_failed = true;
    return;
  }

  client().init(&gameAdapter());
  client().setSnapshotProvider([](GameSnapshot& s) { mc::buildSnapshot(s); });
  client().onMenuToggled = [](bool open) {
    mc::setMouseGrabbed(!open);
    dlogf("fabric: menu %s", open ? "opened" : "closed");
  };
  client().menuBackdropControl = true;

  g_ready = true;
  dlogf("internal: ready after %d frames (window=%p)", g_tries, window);
}

// Minecraft's texture uploads set GL_UNPACK_SKIP_PIXELS/ROWS/ALIGNMENT and leave
// them set; the ImGui backend only resets ROW_LENGTH before uploading the font
// atlas. Inheriting a nonzero skip uploads the atlas shifted: scrambled glyphs
// and filled rects sampling the wrong "white" texel (invisible panels). Reset to
// GL defaults for our frame and give the game its values back afterwards.
struct UnpackStateGuard {
  static constexpr GLenum kIds[] = { GL_UNPACK_SWAP_BYTES, GL_UNPACK_LSB_FIRST, GL_UNPACK_ROW_LENGTH,
                                     GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_ALIGNMENT,
                                     0x806E /* IMAGE_HEIGHT */, 0x806D /* SKIP_IMAGES */ };
  static constexpr GLint kDefaults[] = { 0, 0, 0, 0, 0, 4, 0, 0 };
  GLint saved[8];
  UnpackStateGuard() {
    for (int i = 0; i < 8; i++) { glGetIntegerv(kIds[i], &saved[i]); glPixelStorei(kIds[i], kDefaults[i]); }
  }
  ~UnpackStateGuard() { for (int i = 0; i < 8; i++) glPixelStorei(kIds[i], saved[i]); }
};

void stopPresentation() {
  g_failed = true;
  if (!g_ready) return;
  g_ready = false;
  uninstallInput(g_window);
  client().setMenuOpen(false);
  mc::setActivityObserver(false);
  client().shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui::DestroyContext();
  g_window = nullptr;
  g_haveRenderThread = false;
  dlogf("internal: presenter stopped");
}

PresentStatus presentFrame() {
  if (g_failed) return PresentStatus::Failed;
  if (!jvm::init() || !mc::frameBegin()) return PresentStatus::Waiting;
  struct FrameRefs {
    ~FrameRefs() { mc::frameEnd(); }
  } refs;
  ensureInit();
  if (!g_ready) return g_failed ? PresentStatus::Failed : PresentStatus::Waiting;

  // Title screen, server list, loading: Grinch stays out of the input path completely.
  // In a world: hook in, and stay in front if somebody re-registered a callback.
  if (client().inGame()) installInput(g_window);
  else uninstallInput(g_window);
  UnpackStateGuard unpack;
  runGameThreadQueue();
  ImGui_ImplOpenGL3_NewFrame();
  inputNewFrame();
  ImGui::NewFrame();
  menu::render();
  DrawList dl = makeDrawList(ImGui::GetBackgroundDrawList()), front = makeDrawList(ImGui::GetForegroundDrawList());
#ifdef GRINCH_TRACE
  trace::step();
  trace::countDraws(dl);
#endif
  ImVec2 display = ImGui::GetIO().DisplaySize;
  client().front = &front;
  client().frame(dl, static_cast<int>(display.x), static_cast<int>(display.y));
  client().front = nullptr;
  ImGui::Render();

  float backdrop = menu::backdropAlpha();
  Module* opts = client().mm().byId("options");
  std::string bg = opts ? opts->enumVal("options-menu-background") : "Black";
  if (backdrop > 0.01f && bg != "See Through") {
    int fbw = 0, fbh = 0;
    glfw::api.getFramebufferSize(g_window, &fbw, &fbh);
    if (fbw > 0 && fbh > 0) {
      blur::ensure(fbw, fbh);
      if (bg == "Blur") blur::drawBackdrop(0.18f, backdrop, (int)opts->fval("options-menu-blur"));
      else blur::drawBackdrop(1.f, backdrop, 1);
    }
  }
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  return PresentStatus::Ready;
}

} // namespace grinch::internal
