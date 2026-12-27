// Grinch.exe: the window. Pick a running Minecraft, load Grinch into it (inject.cpp).
// A list box and a button of Windows, drawn in the colors of the menu, so keyboard and screen readers work.
#include "inject.h"
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <algorithm>
#include <memory>
#include <set>
#include <thread>
#include "core/theme.h"
#include "schibsted-grotesk/font_data.h"

namespace {
namespace theme = grinch::theme;
constexpr UINT WM_LOADED = WM_APP + 1; // lParam: Result*, owned by the receiver
constexpr UINT WM_LOAD = WM_APP + 2;   // posted, so that the button is done with its click before it is disabled
constexpr int kList = 101, kLoad = 102, // not 1 and 2: those are IDOK and IDCANCEL
              kWidth = 440, kHeight = 400, kPad = 24, kRow = 56;
constexpr uint32_t kError = 0xFFE0907F, kPressed = 0xFF87A862, kLit = 0xFFAFD085;

struct Result { DWORD pid; bool ok; std::wstring text; };
struct App {
  HWND window, list, button;
  HFONT title, strong, text, small;
  UINT dpi = 96;
  std::vector<Game> games;
  std::set<DWORD> loaded;
  std::wstring status;
  bool failed = false, busy = false, closing = false, hot = false;
} app;

int px(int v) { return MulDiv(v, app.dpi, 96); }
COLORREF rgb(uint32_t c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
std::wstring wide(const std::string& s) {
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}
void fill(HDC dc, const RECT& r, uint32_t c) { SetDCBrushColor(dc, rgb(c)); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
void rounded(HDC dc, const RECT& r, float radius, uint32_t c, uint32_t border = 0) {
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  float d = radius * 2, x = r.left + .5f, y = r.top + .5f, w = r.right - r.left - 1.f, h = r.bottom - r.top - 1.f;
  Gdiplus::GraphicsPath p;
  p.AddArc(x, y, d, d, 180, 90);
  p.AddArc(x + w - d, y, d, d, 270, 90);
  p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
  p.AddArc(x, y + h - d, d, d, 90, 90);
  p.CloseFigure();
  Gdiplus::SolidBrush brush{ Gdiplus::Color(c) };
  g.FillPath(&brush, &p);
  if (border) { Gdiplus::Pen pen(Gdiplus::Color(border), (float)px(1)); g.DrawPath(&pen, &p); }
}
void text(HDC dc, HFONT f, uint32_t c, RECT r, const std::wstring& s, UINT format) {
  SelectObject(dc, f);
  SetTextColor(dc, rgb(c));
  SetBkMode(dc, TRANSPARENT);
  DrawTextW(dc, s.c_str(), (int)s.size(), &r, format | DT_NOPREFIX);
}

RECT area(int left, int top, int right, int bottom) { return { px(left), px(top), px(right), px(bottom) }; }
RECT listArea() { return area(kPad, 100, kWidth - kPad, 100 + 2 * kRow); }
RECT buttonArea() { return area(kPad, 232, kWidth - kPad, 276); }
RECT statusArea() { return area(kPad, 292, kWidth - kPad, kHeight - 16); }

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
  std::wstring label = app.busy ? L"Wird geladen \x2026" : done ? L"Grinch ist geladen" : L"Grinch laden";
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
}
void selectionChanged() {
  int i = selected();
  if (!app.busy) setStatus(i >= 0 && app.loaded.count(app.games[i].pid) ? L"Dr\x00FC" L"ck in einer Welt Rechte Shift, dann \x00F6" L"ffnet sich das Men\x00FC." : L"");
  updateButton();
}
void refresh() { // once a second; the list is only rebuilt when something changed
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
void load() {
  int i = selected();
  if (i < 0 || app.busy || app.loaded.count(app.games[i].pid)) return;
  app.busy = true;
  setStatus(L"");
  updateButton();
  std::thread([g = app.games[i], window = app.window] {
    auto* r = new Result{ g.pid, true, L"" };
    try {
      std::string hooks = inject(g);
      if (hooks.rfind("ohne", 0) == 0) r->text = L" Es fehlt etwas (" + wide(hooks) + L").";
    } catch (const std::exception& e) { r->ok = false; r->text = wide(e.what()); }
    PostMessageW(window, WM_LOADED, 0, reinterpret_cast<LPARAM>(r));
  }).detach();
}

void paint(HDC dc) {
  RECT all;
  GetClientRect(app.window, &all);
  fill(dc, all, theme::INK);
  const int right = kWidth - kPad;
  text(dc, app.title, theme::TEXT, area(kPad, 20, right, 52), L"Grinch", DT_SINGLELINE | DT_VCENTER);
  text(dc, app.small, theme::TEXT_FAINT, area(kPad, 20, right, 52), wide("Version " GRINCH_VERSION), DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
  text(dc, app.text, theme::TEXT_DIM, area(kPad, 68, right, 92), app.games.size() > 1 ? L"W\x00E4hle dein Minecraft" : L"Dein Minecraft", DT_SINGLELINE | DT_VCENTER);
  if (app.games.empty()) {
    RECT r = listArea();
    rounded(dc, r, (float)px(8), theme::RAIL);
    text(dc, app.strong, theme::TEXT, area(kPad + 16, 120, right - 16, 144), L"Noch kein Minecraft offen", DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    text(dc, app.text, theme::TEXT_DIM, area(kPad + 16, 148, right - 16, 196), L"Starte Minecraft 1.21.11 mit Fabric.\nEs erscheint dann hier von selbst.", DT_WORDBREAK | DT_CENTER);
  }
  text(dc, app.text, app.failed ? kError : theme::TEXT_DIM, statusArea(), app.status, DT_WORDBREAK);
}
void drawRow(const DRAWITEMSTRUCT& d) {
  if (d.itemID >= app.games.size()) return;
  const Game& g = app.games[d.itemID];
  HDC dc = CreateCompatibleDC(d.hDC);
  RECT r{ 0, 0, d.rcItem.right - d.rcItem.left, d.rcItem.bottom - d.rcItem.top };
  HBITMAP bmp = CreateCompatibleBitmap(d.hDC, r.right, r.bottom);
  HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = GetCurrentObject(dc, OBJ_FONT);
  fill(dc, r, theme::INK);
  bool on = d.itemState & ODS_SELECTED, focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
  RECT card{ 0, 0, r.right, r.bottom - px(6) };
  rounded(dc, card, (float)px(8), on ? theme::RAISED : theme::RAIL, focus ? theme::ACCENT : on ? 0xFF46534D : 0);
  bool done = app.loaded.count(g.pid);
  int side = done ? px(84) : px(16);
  text(dc, app.strong, theme::TEXT, { px(16), px(7), r.right - side, px(27) }, g.title.empty() ? L"Minecraft" : g.title, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  text(dc, app.small, theme::TEXT_FAINT, { px(16), px(26), r.right - side, px(44) }, L"Prozess " + std::to_wstring(g.pid), DT_SINGLELINE | DT_VCENTER);
  if (done) text(dc, app.small, theme::ACCENT, { r.right - side, 0, r.right - px(16), card.bottom }, L"Geladen", DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
  BitBlt(d.hDC, d.rcItem.left, d.rcItem.top, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
  DeleteObject(bmp); DeleteDC(dc);
}
void drawButton(const DRAWITEMSTRUCT& d) {
  bool off = d.itemState & ODS_DISABLED, down = d.itemState & ODS_SELECTED, focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
  fill(d.hDC, d.rcItem, theme::INK);
  rounded(d.hDC, d.rcItem, (float)px(8), off ? theme::RAISED : down ? kPressed : app.hot ? kLit : theme::ACCENT, focus && !off ? theme::TEXT : 0);
  wchar_t label[64];
  GetWindowTextW(d.hwndItem, label, 64);
  HGDIOBJ old = GetCurrentObject(d.hDC, OBJ_FONT);
  text(d.hDC, app.strong, off ? theme::TEXT_FAINT : theme::RAIL, d.rcItem, label, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  SelectObject(d.hDC, old);
}

WNDPROC g_button;
LRESULT CALLBACK onButton(HWND w, UINT m, WPARAM wp, LPARAM lp) { // hover
  if (m == WM_MOUSEMOVE && !app.hot) {
    app.hot = true;
    TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, w, 0 };
    TrackMouseEvent(&t);
    InvalidateRect(w, nullptr, FALSE);
  } else if (m == WM_MOUSELEAVE) { app.hot = false; InvalidateRect(w, nullptr, FALSE); }
  else if (m == WM_ERASEBKGND) return 1;
  return CallWindowProcW(g_button, w, m, wp, lp);
}

void layout() {
  for (HFONT* f : { &app.title, &app.strong, &app.text, &app.small }) if (*f) DeleteObject(*f);
  auto font = [](int size, const wchar_t* face, int weight) {
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  app.title = font(24, L"Schibsted Grotesk", FW_BOLD);
  app.strong = font(15, L"Schibsted Grotesk", FW_SEMIBOLD);
  app.text = font(14, L"Schibsted Grotesk", FW_NORMAL);
  app.small = font(12, L"Schibsted Grotesk", FW_NORMAL);
  RECT r = listArea(), b = buttonArea();
  MoveWindow(app.list, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
  MoveWindow(app.button, b.left, b.top, b.right - b.left, b.bottom - b.top, TRUE);
  ListBox_SetItemHeight(app.list, 0, px(kRow));
  InvalidateRect(app.window, nullptr, FALSE);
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
      g_button = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(app.button, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(onButton)));
      SetTimer(w, 1, 1000, nullptr);
      return 0;
    }
    case WM_TIMER: refresh(); return 0;
    case WM_COMMAND:
      if (LOWORD(wp) == kList && HIWORD(wp) == LBN_SELCHANGE) selectionChanged();
      else if (LOWORD(wp) == kList && HIWORD(wp) == LBN_DBLCLK) PostMessageW(w, WM_LOAD, 0, 0);
      else if (LOWORD(wp) == kLoad && HIWORD(wp) == BN_CLICKED) PostMessageW(w, WM_LOAD, 0, 0);
      else if (LOWORD(wp) == IDCANCEL) SendMessageW(w, WM_CLOSE, 0, 0);
      return 0;
    case DM_GETDEFID: return MAKELRESULT(kLoad, DC_HASDEFID); // Enter
    case WM_LOAD: load(); return 0;
    case WM_LOADED: {
      std::unique_ptr<Result> r(reinterpret_cast<Result*>(lp));
      app.busy = false;
      if (app.closing) { DestroyWindow(w); return 0; }
      if (r->ok) app.loaded.insert(r->pid);
      setStatus(r->ok ? L"Fertig. Dr\x00FC" L"ck in einer Welt Rechte Shift, dann \x00F6" L"ffnet sich das Men\x00FC. Dieses Fenster kannst du schlie\x00DF" L"en." + r->text : r->text, !r->ok);
      InvalidateRect(app.list, nullptr, FALSE);
      updateButton();
      return 0;
    }
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = px(kRow); return TRUE;
    case WM_DRAWITEM: {
      const auto& d = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
      if (d.CtlID == kList) drawRow(d); else drawButton(d);
      return TRUE;
    }
    case WM_CTLCOLORLISTBOX: SetDCBrushColor((HDC)wp, rgb(theme::INK)); return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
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
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  Gdiplus::GdiplusStartup(&token, &input, nullptr);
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
  HWND w = CreateWindowExW(WS_EX_CONTROLPARENT, c.lpszClassName, L"Grinch", style, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, inst, nullptr);
  if (!w) return 1;
  BOOL dark = TRUE;
  DwmSetWindowAttribute(w, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
  app.dpi = GetDpiForWindow(w);
  RECT r{ 0, 0, px(kWidth), px(kHeight) };
  AdjustWindowRectExForDpi(&r, style, FALSE, WS_EX_CONTROLPARENT, app.dpi);
  SetWindowPos(w, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
  layout();
  refresh();
  ShowWindow(w, show);
  SetFocus(app.games.empty() ? w : app.button);
  for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;)
    if (!IsDialogMessageW(w, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
  Gdiplus::GdiplusShutdown(token);
  return 0;
}
