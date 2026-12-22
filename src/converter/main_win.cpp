// VRoid Converter.exe: started by the game plug-in (--auto) or by double-clicking. Shows a small progress window only when there is work to do.
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include "builder.h"
#include <mutex>
#include <thread>
extern std::string g_log;

static HWND g_wnd, g_text, g_bar; static std::mutex g_mu; static float g_done; static std::string g_what = "Starting...";
static std::wstring wide(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0); std::wstring w(size_t(n), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n); return w; }
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
   if (m == WM_TIMER) { std::string t; float d; { std::lock_guard<std::mutex> k(g_mu); t = g_what; d = g_done; } SetWindowTextW(g_text, wide(t).c_str()); SendMessageW(g_bar, PBM_SETPOS, WPARAM(d * 1000), 0); return 0; }
   if (m == WM_CLOSE) return 0;                                       // finishes on its own
   return DefWindowProcW(h, m, w, l);
}
static void open(HINSTANCE in) {
   INITCOMMONCONTROLSEX ic{sizeof ic, ICC_PROGRESS_CLASS}; InitCommonControlsEx(&ic);
   WNDCLASSW c{}; c.lpfnWndProc = proc; c.hInstance = in; c.hbrBackground = HBRUSH(COLOR_BTNFACE + 1); c.lpszClassName = L"VRoidBF2"; c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.hIcon = LoadIconW(nullptr, IDI_APPLICATION); RegisterClassW(&c);
   RECT r{0, 0, 440, 104}; AdjustWindowRect(&r, WS_CAPTION, FALSE); int w = r.right - r.left, h = r.bottom - r.top;
   g_wnd = CreateWindowExW(WS_EX_TOPMOST, c.lpszClassName, L"VRoid avatars for Battlefront II", WS_CAPTION, (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, in, nullptr);
   g_text = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS, 20, 20, 400, 20, g_wnd, nullptr, in, nullptr); g_bar = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 20, 52, 400, 22, g_wnd, nullptr, in, nullptr);
   SendMessageW(g_text, WM_SETFONT, WPARAM(GetStockObject(DEFAULT_GUI_FONT)), TRUE); SendMessageW(g_bar, PBM_SETRANGE32, 0, 1000); SetTimer(g_wnd, 1, 100, nullptr); ShowWindow(g_wnd, SW_SHOWNORMAL); UpdateWindow(g_wnd);
}

int WINAPI wWinMain(HINSTANCE in, HINSTANCE, LPWSTR cmd, int) {
   bool automatic = wcsstr(cmd, L"--auto") != nullptr; const wchar_t* title = L"VRoid avatars for Battlefront II";
   HANDLE mx = CreateMutexW(nullptr, FALSE, L"VRoidBF2Converter"); if (mx) WaitForSingleObject(mx, INFINITE);
   wchar_t path[32768] = L""; GetModuleFileNameW(nullptr, path, 32767); fs::path root = fs::path(path).parent_path(), game = root.parent_path();
   BuildReport rep; std::string error; HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
   std::thread t([&] {
      try { rep = buildAll(game, !automatic && (GetAsyncKeyState(VK_SHIFT) & 0x8000), [](float d, const std::string& w) { std::lock_guard<std::mutex> k(g_mu); g_done = d; g_what = w; }); }
      catch (std::exception& e) { error = e.what(); } catch (...) { error = "unexpected error"; }
      SetEvent(finished);
   });
   DWORD start = GetTickCount();
   for (;;) {
      DWORD r = MsgWaitForMultipleObjects(1, &finished, FALSE, 100, QS_ALLINPUT); if (r == WAIT_OBJECT_0) break;
      if (!g_wnd && GetTickCount() - start > 400) open(in);
      MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
   }
   t.join(); if (g_wnd) DestroyWindow(g_wnd);
   if (!error.empty()) g_log += "PROBLEM: " + error + "\n";
   if (!rep.upToDate || !error.empty()) try { std::string l; for (char c : g_log) { if (c == '\n') l += '\r'; l += c; } writeText(root / "Converter log.txt", l); } catch (std::exception&) {}
   std::string problems; int shown = 0; for (size_t i = 0; i < g_log.size();) { size_t e = g_log.find('\n', i); if (e == std::string::npos) e = g_log.size(); std::string l = g_log.substr(i, e - i); i = e + 1; if (l.compare(0, 9, "PROBLEM: ") == 0 && ++shown <= 8) problems += "\n- " + l.substr(9); }
   if (shown > 8) problems += strf("\n... and %d more, see \"Converter log.txt\"", shown - 8);
   if (!problems.empty()) MessageBoxW(nullptr, wide((error.empty() ? "Some things need your attention:\n" : "The avatars could not be converted:\n") + problems + (automatic ? "\n\nPress OK to continue to the game." : "")).c_str(), title, MB_OK | MB_ICONWARNING | MB_TOPMOST);
   else if (!automatic) MessageBoxW(nullptr, rep.upToDate ? L"Everything is up to date. Start the game and have fun!" : wide(strf("%d converted avatar model(s) are ready for %d unit type(s). Start the game and have fun!", rep.avatars, rep.units)).c_str(), title, MB_OK | MB_ICONINFORMATION);
   if (mx) { ReleaseMutex(mx); CloseHandle(mx); } return error.empty() ? 0 : 1;
}
