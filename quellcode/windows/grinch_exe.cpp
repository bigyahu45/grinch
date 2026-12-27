// Grinch.exe: the window. Pick a running Minecraft, load Grinch into it (inject.cpp).
// A list box and a button of Windows, drawn in the colors picked in the menu, so keyboard and screen readers work.
#include "inject.h"
#include "update.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <set>
#include <thread>
#include "core/theme.h"
#include "schibsted-grotesk/font_data.h"

namespace {
namespace theme = grinch::theme;
constexpr UINT WM_LOADED = WM_APP + 1; // lParam: Result*, owned by the receiver
constexpr UINT WM_LOAD = WM_APP + 2, WM_JAR = WM_APP + 4;   // posted, so that the button is done with its click before it is disabled
constexpr int kList = 101, kLoad = 102, kJar = 103, // not 1 and 2: those are IDOK and IDCANCEL
              kWidth = 420, kHeight = 400, kPad = 20, kHead = 46, kRow = 48;

// next: a newer Grinch.exe to go on with. checked: only looked for updates, nothing was loaded.
struct Result { DWORD pid; bool ok; std::wstring text; std::wstring next; bool checked = false, jar = false; };
// jar: only the mod JAR was downloaded; text is where it is.
constexpr UINT WM_STATUS = WM_APP + 3; // lParam: std::wstring*, owned by the receiver
constexpr int kBlocks = 27, kFrame = 2; // loading bar; timer id
constexpr ULONGLONG kLeast = 700, kFill = 350; // ms: long enough to be seen, then the bar fills up
struct App {
  HWND window, list, button, jar;
  HWND hot = nullptr, working = nullptr; // button under the mouse; button that shows the loading bar
  HFONT title, strong, text, small;
  UINT dpi = 96;
  std::vector<Game> games;
  std::set<DWORD> loaded;
  std::wstring status;
  bool updated = false;               // started by an update: do not look again
  DWORD wanted = 0;                   // the game that was being loaded before the update
  bool failed = false, busy = false, closing = false;
  bool still = false;                 // Windows: "show animations" is off
  ULONGLONG started = 0, landed = 0;  // loading animation: begin, and when Java had answered
  std::unique_ptr<Result> result;     // shown once the bar is full
} app;

int px(int v) { return MulDiv(v, app.dpi, 96); }
COLORREF rgb(uint32_t c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
std::wstring wide(const std::string& s) {
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}
void fill(HDC dc, const RECT& r, uint32_t c) { SetDCBrushColor(dc, rgb(c)); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
// flat with a hairline, like in the menu
void block(HDC dc, const RECT& r, uint32_t c, bool edge = true) {
  fill(dc, r, edge ? theme::mix(theme::tint(theme::INK), theme::text(), 0.13f) : c);
  if (edge) fill(dc, { r.left + px(1), r.top + px(1), r.right - px(1), r.bottom - px(1) }, c);
}
// The menu keeps its colors in menu.json. Without one: the defaults.
bool readColors() {
  float hue = theme::kDefaultHue, tone = theme::kDefaultTone, client = theme::kNoColor;
  wchar_t local[MAX_PATH] = {};
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  if (n && n < MAX_PATH) {
    HANDLE f = CreateFileW((std::wstring(local) + L"\\Grinch\\menu.json").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    char data[1024] = {};
    if (f != INVALID_HANDLE_VALUE) {
      if (!ReadFile(f, data, sizeof data - 1, &n, nullptr)) data[0] = 0;
      CloseHandle(f);
    }
    auto number = [&](const char* key, float& out, float high) {
      const char* at = std::strstr(data, key);
      if (!at) return;
      const float v = std::strtof(at + std::strlen(key), nullptr);
      if (v >= 0.f && v <= high) out = v;
    };
    number("\"hue\":", hue, 360.f);
    number("\"tone\":", tone, 100.f);
    number("\"client\":", client, 360.f); // below 0: none
  }
  const bool changed = hue != theme::liveHue || tone != theme::liveTone || client != theme::liveClientHue;
  theme::setHue(hue);
  theme::setTone(tone);
  theme::setClientHue(client);
  return changed;
}
void text(HDC dc, HFONT f, uint32_t c, RECT r, const std::wstring& s, UINT format) {
  SelectObject(dc, f);
  SetTextColor(dc, rgb(c));
  SetBkMode(dc, TRANSPARENT);
  DrawTextW(dc, s.c_str(), (int)s.size(), &r, format | DT_NOPREFIX);
}

RECT area(int left, int top, int right, int bottom) { return { px(left), px(top), px(right), px(bottom) }; }
RECT listArea() { return area(kPad, 92, kWidth - kPad, 92 + 2 * kRow); }
RECT buttonArea() { return area(kPad, 204, kWidth - kPad, 242); }
RECT jarArea() { return area(kPad, 250, kWidth - kPad, 284); }
RECT statusArea() { return area(kPad, 298, kWidth - kPad, kHeight - 8); }

int selected() { int i = ListBox_GetCurSel(app.list); return i >= 0 && i < (int)app.games.size() ? i : -1; }
void setStatus(const std::wstring& s, bool failed = false) {
  if (s == app.status && failed == app.failed) return;
  app.status = s; app.failed = failed;
  RECT r = statusArea();
  InvalidateRect(app.window, &r, FALSE);
}
void updateButton() {
  int i = selected();
  bool done = i >= 0 && app.loaded.count(app.games[i].pid);
  std::wstring label = app.busy && app.working == app.button ? L"Bitte warten" : done ? L"Grinch ist geladen" : L"Grinch laden";
  wchar_t now[64];
  GetWindowTextW(app.button, now, 64);
  if (label != now) SetWindowTextW(app.button, label.c_str());
  BOOL on = i >= 0 && !done && !app.busy;
  if (on != IsWindowEnabled(app.button)) {
    bool focus = GetFocus() == app.button;
    EnableWindow(app.button, on);
    if (focus && !on) SetFocus(app.games.empty() ? app.window : app.list);
  }
  InvalidateRect(app.button, nullptr, FALSE);
  if (app.busy == !!IsWindowEnabled(app.jar)) {
    if (GetFocus() == app.jar) SetFocus(app.window);
    EnableWindow(app.jar, !app.busy);
  }
  InvalidateRect(app.jar, nullptr, FALSE);
}
void selectionChanged() {
  int i = selected();
  if (!app.busy) setStatus(i >= 0 && app.loaded.count(app.games[i].pid) ? L"Dr\x00FC" L"ck in einer Welt Rechte Shift, dann \x00F6" L"ffnet sich das Men\x00FC." : L"");
  updateButton();
}
void titleBar() {
  BOOL dark = !theme::light();
  DwmSetWindowAttribute(app.window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
}
void refresh() { // once a second; the list is only rebuilt when something changed
  if (readColors()) { titleBar(); RedrawWindow(app.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN); }
  if (app.busy) return;
  std::vector<Game> games = findGames();
  std::sort(games.begin(), games.end(), [](const Game& a, const Game& b) { return a.pid < b.pid; }); // windows come in z-order
  bool same = games.size() == app.games.size();
  for (size_t i = 0; same && i < games.size(); i++)
    same = games[i].pid == app.games[i].pid && games[i].title == app.games[i].title && games[i].jvmBase == app.games[i].jvmBase;
  if (same) return;
  int i = selected();
  DWORD pid = i >= 0 ? app.games[i].pid : 0;
  app.games = std::move(games);
  for (auto it = app.loaded.begin(); it != app.loaded.end();) // Windows uses process numbers again
    it = std::any_of(app.games.begin(), app.games.end(), [&](const Game& g) { return g.pid == *it; }) ? std::next(it) : app.loaded.erase(it);
  SendMessageW(app.list, WM_SETREDRAW, FALSE, 0);
  ListBox_ResetContent(app.list);
  int pick = app.games.empty() ? -1 : 0;
  for (size_t k = 0; k < app.games.size(); k++) {
    ListBox_AddString(app.list, app.games[k].title.c_str());
    if (app.games[k].pid == pid) pick = (int)k;
  }
  ListBox_SetCurSel(app.list, pick);
  SendMessageW(app.list, WM_SETREDRAW, TRUE, 0);
  ShowWindow(app.list, app.games.empty() ? SW_HIDE : SW_SHOWNA);
  InvalidateRect(app.window, nullptr, FALSE);
  InvalidateRect(app.list, nullptr, TRUE);
  if (pick < 0 || app.games[pick].pid != pid) selectionChanged(); else updateButton();
}
void begin(HWND button, const std::wstring& status) {
  app.busy = true;
  app.working = button;
  BOOL moves = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
  app.still = !moves;
  app.started = GetTickCount64();
  app.landed = 0;
  SetTimer(app.window, kFrame, 16, nullptr);
  setStatus(status);
  updateButton();
}
void fetchJar() {
  if (app.busy) return;
  begin(app.jar, L"Die neueste Mod-Datei wird geholt \x2026");
  std::thread([window = app.window] {
    auto* r = new Result{ 0, true, L"", L"", false, true };
    try { r->text = downloadMod(); }
    catch (const std::exception& e) { r->ok = false; r->text = wide(e.what()) + L"."; }
    PostMessageW(window, WM_LOADED, 0, reinterpret_cast<LPARAM>(r));
  }).detach();
}
// First the newest version, then (with a game) load it. Without a connection the version in here is used.
void work(const Game* game) {
  begin(app.button, app.updated ? L"Grinch wird in dein Minecraft geladen \x2026" : L"Suche nach der neuesten Version \x2026");
  std::thread([g = game ? *game : Game{}, window = app.window, look = !app.updated] {
    auto* r = new Result{ g.pid, true, L"", L"", !g.pid };
    auto say = [&](const std::wstring& s) { PostMessageW(window, WM_STATUS, 0, reinterpret_cast<LPARAM>(new std::wstring(s))); };
    std::wstring note;
    if (look) try {
      const Update u = findUpdate();
      if (!u.version.empty()) {
        say(L"Version " + wide(u.version) + L" wird geholt \x2026");
        r->next = installUpdate(u);
        PostMessageW(window, WM_LOADED, 0, reinterpret_cast<LPARAM>(r));
        return;
      }
    } catch (const std::exception& e) {
      note = L" Kein Update m\x00F6glich (" + wide(e.what()) + L").";
    }
    if (!g.pid) { r->text = note; PostMessageW(window, WM_LOADED, 0, reinterpret_cast<LPARAM>(r)); return; }
    say(L"Grinch wird in dein Minecraft geladen \x2026");
    try {
      std::string hooks = inject(g);
      if (hooks.rfind("ohne", 0) == 0) r->text = L" Es fehlt etwas (" + wide(hooks) + L").";
      r->text += note;
    } catch (const std::exception& e) { r->ok = false; r->text = wide(e.what()); }
    PostMessageW(window, WM_LOADED, 0, reinterpret_cast<LPARAM>(r));
  }).detach();
}
void load() {
  const int i = selected();
  if (i >= 0 && !app.busy && !app.loaded.count(app.games[i].pid)) work(&app.games[i]);
}
// The new version takes over: same place on the screen, and it goes on loading.
bool handOver(const Result& r) {
  RECT at{};
  GetWindowRect(app.window, &at);
  // Minimized, a window stands at -32000: the new one would open where nobody sees it.
  WINDOWPLACEMENT place{ sizeof place };
  if (IsIconic(app.window) && GetWindowPlacement(app.window, &place)) at = place.rcNormalPosition;
  std::wstring cmd = L"\"" + r.next + L"\" --aktualisiert " + std::to_wstring(r.pid) + L" " + std::to_wstring(at.left) + L" " + std::to_wstring(at.top);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(r.next.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  AllowSetForegroundWindow(pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

void paint(HDC dc) {
  RECT all;
  GetClientRect(app.window, &all);
  fill(dc, all, theme::tint(theme::INK));
  fill(dc, area(0, 0, kWidth, kHead), theme::tint(theme::RAIL));
  fill(dc, area(0, kHead, kWidth, kHead + 1), theme::mix(theme::tint(theme::INK), theme::text(), 0.20f));
  const int right = kWidth - kPad;
  text(dc, app.title, theme::text(), area(kPad, 0, right, kHead), L"Grinch", DT_SINGLELINE | DT_VCENTER);
  text(dc, app.text, theme::textDim(), area(kPad, 1, right, kHead), wide(GRINCH_VERSION), DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
  text(dc, app.text, theme::textDim(), area(kPad, 60, right, 84), app.games.size() > 1 ? L"W\x00E4hle dein Minecraft" : L"Dein Minecraft", DT_SINGLELINE | DT_VCENTER);
  if (app.games.empty()) {
    block(dc, listArea(), theme::tint(theme::INK));
    text(dc, app.strong, theme::text(), area(kPad + 12, 102, right - 12, 124), L"Noch kein Minecraft offen", DT_SINGLELINE | DT_VCENTER);
    text(dc, app.text, theme::textDim(), area(kPad + 12, 128, right - 12, 184), L"Starte Minecraft 1.21.11 mit Fabric.\nEs erscheint dann hier von selbst.", DT_WORDBREAK);
  }
  RECT s = statusArea();
  if (app.failed && !app.status.empty()) { // a pastel block marks an error, the text itself stays readable
    fill(dc, { s.left, s.top + px(2), s.left + px(5), s.top + px(18) }, theme::RED);
    s.left += px(14);
  }
  text(dc, app.text, theme::text(), s, app.status, DT_WORDBREAK);
}
void drawRow(const DRAWITEMSTRUCT& d) {
  if (d.itemID >= app.games.size()) return;
  const Game& g = app.games[d.itemID];
  HDC dc = CreateCompatibleDC(d.hDC);
  RECT r{ 0, 0, d.rcItem.right - d.rcItem.left, d.rcItem.bottom - d.rcItem.top };
  HBITMAP bmp = CreateCompatibleBitmap(d.hDC, r.right, r.bottom);
  HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = GetCurrentObject(dc, OBJ_FONT);
  bool on = d.itemState & ODS_SELECTED, focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
  const uint32_t back = theme::tint(on ? theme::RAISED : theme::INK), front = theme::text();
  if (on) block(dc, r, back, false); else fill(dc, r, back);
  if (focus) { SetDCBrushColor(dc, rgb(theme::accentText())); FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
  bool done = app.loaded.count(g.pid);
  const int side = done ? px(84) : px(12);
  text(dc, app.strong, front, { px(12), px(5), r.right - side, px(26) }, g.title.empty() ? L"Minecraft" : g.title, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  text(dc, app.small, on ? theme::mix(back, front, 0.75f) : theme::textDim(), { px(12), px(25), r.right - side, px(42) }, L"Prozess " + std::to_wstring(g.pid), DT_SINGLELINE | DT_VCENTER);
  if (done) {
    RECT tag{ r.right - px(74), px(13), r.right - px(12), px(35) };
    fill(dc, tag, theme::accent());
    text(dc, app.small, theme::ON_ACCENT, tag, L"Geladen", DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  }
  BitBlt(d.hDC, d.rcItem.left, d.rcItem.top, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
  DeleteObject(bmp); DeleteDC(dc);
}
// How long the bar takes is up to Java, so it shows work, not percent: a run of blocks passes through,
// and only when Grinch is really in, the bar fills up.
float blockLight(int i, ULONGLONG now) {
  const float at = app.landed ? (float)(now - app.landed) / kFill * kBlocks : -1.f;
  if (at > i) return 1.f;
  if (app.still) return 0.45f;
  const float span = kBlocks + 10.f, head = std::fmod((now - app.started) / 1100.f, 1.f) * span;
  const float behind = head - i;
  return behind < 0.f || behind > 10.f ? 0.f : 1.f - behind / 10.f;
}
void drawBar(HDC dc, RECT r) {
  block(dc, r, theme::tint(theme::INK));
  InflateRect(&r, -px(5), -px(5));
  const ULONGLONG now = GetTickCount64();
  const int gap = px(3), w = r.right - r.left + gap;
  for (int i = 0; i < kBlocks; i++)
    fill(dc, { r.left + w * i / kBlocks, r.top, r.left + w * (i + 1) / kBlocks - gap, r.bottom },
         theme::mix(theme::mix(theme::tint(theme::RAIL), theme::text(), 0.10f), theme::accent(), blockLight(i, now)));
}
void drawButton(const DRAWITEMSTRUCT& d) {
  if (app.busy && d.hwndItem == app.working) { // buffered: it is drawn 60 times a second
    const RECT r{ 0, 0, d.rcItem.right - d.rcItem.left, d.rcItem.bottom - d.rcItem.top };
    HDC dc = CreateCompatibleDC(d.hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d.hDC, r.right, r.bottom);
    HGDIOBJ old = SelectObject(dc, bmp);
    drawBar(dc, r);
    BitBlt(d.hDC, d.rcItem.left, d.rcItem.top, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp); DeleteDC(dc);
    return;
  }
  bool off = d.itemState & ODS_DISABLED, down = d.itemState & ODS_SELECTED, focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
  const bool main = d.hwndItem == app.button, hot = d.hwndItem == app.hot; // only the main button is filled with the color
  const uint32_t back = off ? theme::tint(theme::INK) : !main ? theme::tint(down || hot ? theme::RAISED : theme::INK) : down ? theme::mix(theme::accent(), 0xFF000000, 0.15f) : hot ? theme::mix(theme::accent(), 0xFFFFFFFF, 0.35f) : theme::accent();
  block(d.hDC, d.rcItem, back, off || !main);
  if (focus && !off) { SetDCBrushColor(d.hDC, rgb(theme::text())); FrameRect(d.hDC, &d.rcItem, (HBRUSH)GetStockObject(DC_BRUSH)); }
  wchar_t label[64];
  GetWindowTextW(d.hwndItem, label, 64);
  HGDIOBJ old = GetCurrentObject(d.hDC, OBJ_FONT);
  text(d.hDC, app.strong, off ? theme::textDim() : main ? theme::ON_ACCENT : theme::text(), d.rcItem, label, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  SelectObject(d.hDC, old);
}

WNDPROC g_button;
LRESULT CALLBACK onButton(HWND w, UINT m, WPARAM wp, LPARAM lp) { // hover
  if (m == WM_MOUSEMOVE && app.hot != w) {
    app.hot = w;
    TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, w, 0 };
    TrackMouseEvent(&t);
    InvalidateRect(w, nullptr, FALSE);
  } else if (m == WM_MOUSELEAVE) { if (app.hot == w) app.hot = nullptr; InvalidateRect(w, nullptr, FALSE); }
  else if (m == WM_ERASEBKGND) return 1;
  return CallWindowProcW(g_button, w, m, wp, lp);
}

void layout() {
  for (HFONT* f : { &app.title, &app.strong, &app.text, &app.small }) if (*f) DeleteObject(*f);
  auto font = [](int size, const wchar_t* face, int weight) {
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  app.title = font(20, L"Schibsted Grotesk", FW_BOLD);
  app.strong = font(15, L"Schibsted Grotesk", FW_SEMIBOLD);
  app.text = font(14, L"Schibsted Grotesk", FW_NORMAL);
  app.small = font(12, L"Schibsted Grotesk", FW_NORMAL);
  RECT r = listArea(), b = buttonArea(), j = jarArea();
  MoveWindow(app.list, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
  MoveWindow(app.button, b.left, b.top, b.right - b.left, b.bottom - b.top, TRUE);
  MoveWindow(app.jar, j.left, j.top, j.right - j.left, j.bottom - j.top, TRUE);
  ListBox_SetItemHeight(app.list, 0, px(kRow));
  InvalidateRect(app.window, nullptr, FALSE);
}

void finished() {
  KillTimer(app.window, kFrame);
  std::unique_ptr<Result> r = std::move(app.result);
  app.busy = false;
  if (!r->next.empty()) {
    if (handOver(*r)) { DestroyWindow(app.window); return; }
    r->ok = false;
    r->text = L"Die neue Version ist gespeichert, startet aber nicht. \x00D6" L"ffne Grinch.exe noch einmal.";
  }
  if (r->jar) {
    const size_t cut = r->text.find_last_of(L'\\') + 1;
    setStatus(r->ok ? r->text.substr(cut) + L" liegt in deinen Downloads. Leg sie in den Ordner mods und nimm dort eine \x00E4ltere Grinch-Datei heraus." : r->text, !r->ok);
    updateButton();
    if (GetActiveWindow() == app.window) SetFocus(app.jar);
    if (r->ok) ShellExecuteW(app.window, L"open", L"explorer.exe", (L"/select,\"" + r->text + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    return;
  }
  if (r->checked && r->ok) {
    setStatus(r->text.empty() ? L"Du hast die neueste Version." : r->text.substr(1));
    InvalidateRect(app.window, nullptr, FALSE);
    return updateButton();
  }
  if (r->ok) app.loaded.insert(r->pid);
  setStatus(r->ok ? L"Fertig. Dr\x00FC" L"ck in einer Welt Rechte Shift, dann \x00F6" L"ffnet sich das Men\x00FC. Dieses Fenster kannst du schlie\x00DF" L"en." + r->text : r->text, !r->ok);
  InvalidateRect(app.list, nullptr, FALSE);
  updateButton();
}
void nextFrame() {
  const ULONGLONG now = GetTickCount64();
  if (app.result && !app.result->ok) return finished(); // an error does not wait for the animation
  if (app.result && !app.landed && now - app.started >= kLeast) app.landed = now;
  if (app.landed && now - app.landed >= kFill + 120) return finished();
  if (!app.still || app.landed) InvalidateRect(app.working, nullptr, FALSE);
}

LRESULT CALLBACK onWindow(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_CREATE: {
      app.window = w;
      HINSTANCE inst = GetModuleHandleW(nullptr);
      app.list = CreateWindowExW(0, L"LISTBOX", L"Minecraft", WS_CHILD | WS_TABSTOP | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, w, reinterpret_cast<HMENU>((INT_PTR)kList), inst, nullptr);
      app.button = CreateWindowExW(0, L"BUTTON", L"Grinch laden", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_DISABLED | BS_OWNERDRAW,
        0, 0, 0, 0, w, reinterpret_cast<HMENU>((INT_PTR)kLoad), inst, nullptr);
      app.jar = CreateWindowExW(0, L"BUTTON", L"Neueste Mod-Datei (.jar) herunterladen", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 0, 0, w, reinterpret_cast<HMENU>((INT_PTR)kJar), inst, nullptr);
      SetWindowLongPtrW(app.jar, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(onButton));
      g_button = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(app.button, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(onButton)));
      SetTimer(w, 1, 1000, nullptr);
      return 0;
    }
    case WM_TIMER: if (wp == kFrame) { if (app.busy) nextFrame(); } else refresh(); return 0;
    case WM_COMMAND:
      if (LOWORD(wp) == kList && HIWORD(wp) == LBN_SELCHANGE) selectionChanged();
      else if (LOWORD(wp) == kList && HIWORD(wp) == LBN_DBLCLK) PostMessageW(w, WM_LOAD, 0, 0);
      else if (LOWORD(wp) == kLoad && HIWORD(wp) == BN_CLICKED) PostMessageW(w, WM_LOAD, 0, 0);
      else if (LOWORD(wp) == kJar && HIWORD(wp) == BN_CLICKED) PostMessageW(w, WM_JAR, 0, 0);
      else if (LOWORD(wp) == IDCANCEL) SendMessageW(w, WM_CLOSE, 0, 0);
      return 0;
    case DM_GETDEFID: return MAKELRESULT(GetFocus() == app.jar ? kJar : kLoad, DC_HASDEFID); // Enter
    case WM_LOAD: load(); return 0;
    case WM_JAR: fetchJar(); return 0;
    case WM_STATUS: {
      std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
      if (app.busy) setStatus(*s);
      return 0;
    }
    case WM_LOADED: {
      app.result.reset(reinterpret_cast<Result*>(lp));
      if (app.closing) DestroyWindow(w); // otherwise nextFrame shows it
      return 0;
    }
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = px(kRow); return TRUE;
    case WM_DRAWITEM: {
      const auto& d = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
      if (d.CtlID == kList) drawRow(d); else drawButton(d);
      return TRUE;
    }
    case WM_CTLCOLORLISTBOX: SetDCBrushColor((HDC)wp, rgb(theme::tint(theme::INK))); return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC screen = BeginPaint(w, &ps);
      RECT r;
      GetClientRect(w, &r);
      HDC dc = CreateCompatibleDC(screen);
      HBITMAP bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
      HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = GetCurrentObject(dc, OBJ_FONT);
      paint(dc);
      BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
      SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
      DeleteObject(bmp); DeleteDC(dc);
      EndPaint(w, &ps);
      return 0;
    }
    case WM_DPICHANGED: {
      app.dpi = HIWORD(wp);
      const RECT& r = *reinterpret_cast<RECT*>(lp);
      SetWindowPos(w, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
      layout();
      return 0;
    }
    case WM_CLOSE: // Java is still answering: go away now, end when it is done
      if (app.busy) { app.closing = true; ShowWindow(w, SW_HIDE); } else DestroyWindow(w);
      return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
  int argc = 0, atX = CW_USEDEFAULT, atY = CW_USEDEFAULT;
  if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    if (argc == 5 && !wcscmp(argv[1], L"--aktualisiert")) {
      app.updated = true;
      app.wanted = wcstoul(argv[2], nullptr, 10);
      atX = _wtoi(argv[3]); atY = _wtoi(argv[4]);
    }
    LocalFree(argv);
  }
  std::thread(cleanUpdate).detach();
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  DWORD n;
  AddFontMemResourceEx((void*)kSchibstedRegular, kSchibstedRegularSize, nullptr, &n);
  AddFontMemResourceEx((void*)kSchibstedSemibold, kSchibstedSemiboldSize, nullptr, &n);
  AddFontMemResourceEx((void*)kSchibstedBold, kSchibstedBoldSize, nullptr, &n);

  WNDCLASSEXW c{ sizeof c };
  c.lpfnWndProc = onWindow;
  c.hInstance = inst;
  c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
  c.hIcon = c.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
  c.lpszClassName = L"GrinchLoader";
  RegisterClassExW(&c);
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
  HWND w = CreateWindowExW(WS_EX_CONTROLPARENT, c.lpszClassName, L"Grinch", style, atX, atY, 100, 100, nullptr, nullptr, inst, nullptr);
  if (!w) return 1;
  readColors();
  titleBar();
  app.dpi = GetDpiForWindow(w);
  RECT r{ 0, 0, px(kWidth), px(kHeight) };
  AdjustWindowRectExForDpi(&r, style, FALSE, WS_EX_CONTROLPARENT, app.dpi);
  SetWindowPos(w, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
  layout();
  refresh();
  ShowWindow(w, show);
  SetFocus(app.games.empty() ? w : app.button);
  if (!app.updated) work(nullptr);
  else {
    for (size_t i = 0; app.wanted && i < app.games.size(); i++) if (app.games[i].pid == app.wanted) ListBox_SetCurSel(app.list, (int)i);
    updateButton();
    if (const int i = selected(); app.wanted && i >= 0 && app.games[i].pid == app.wanted) work(&app.games[i]);
    else setStatus(L"Grinch ist jetzt Version " + wide(GRINCH_VERSION) + L".");
    app.updated = false; // from now on every loading looks again
  }
  for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;)
    if (!IsDialogMessageW(w, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
  return 0;
}
