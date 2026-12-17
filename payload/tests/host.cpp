// Wine test host: loads ./version.dll like the Client does, opens a window and pumps messages.
#include <windows.h>
#include <cstdio>

int main() {
  HMODULE dll = LoadLibraryA("version.dll");
  char self[MAX_PATH];
  GetModuleFileNameA(dll, self, MAX_PATH);
  DWORD handle = 0;
  DWORD size = GetFileVersionInfoSizeA("kernel32.dll", &handle);
  std::printf("loaded=%s size=%lu\n", self, size);
  std::fflush(stdout);
  WNDCLASSA wc{};
  wc.lpfnWndProc = DefWindowProcA;
  wc.hInstance = GetModuleHandleA(nullptr);
  wc.lpszClassName = "tcgtest";
  RegisterClassA(&wc);
  HWND w =
      CreateWindowA("tcgtest", "tcg", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
  DWORD end = GetTickCount() + 8000;
  MSG m;
  while (GetTickCount() < end) {
    while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    Sleep(10);
  }
  DestroyWindow(w);
  return size > 0 ? 0 : 1;
}
