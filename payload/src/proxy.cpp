// VERSION.dll proxy: every export jumps to the real system32\version.dll, untouched stack and
// registers, so callers see the original behaviour. Resolved once in DllMain.
#include <windows.h>

// clang-format off
#define TCG_EXPORTS(X)                                                                  \
  X(GetFileVersionInfoA) X(GetFileVersionInfoByHandle) X(GetFileVersionInfoExA)          \
  X(GetFileVersionInfoExW) X(GetFileVersionInfoSizeA) X(GetFileVersionInfoSizeExA)       \
  X(GetFileVersionInfoSizeExW) X(GetFileVersionInfoSizeW) X(GetFileVersionInfoW)         \
  X(VerFindFileA) X(VerFindFileW) X(VerInstallFileA) X(VerInstallFileW)                  \
  X(VerLanguageNameA) X(VerLanguageNameW) X(VerQueryValueA) X(VerQueryValueW)
// clang-format on

extern "C" {
#define X(name) void* tcg_real_##name = nullptr;
TCG_EXPORTS(X)
#undef X
}

// Naked thunks: jmp *tcg_real_<name>.
#define X(name)                                \
  extern "C" void tcg_##name();                \
  __asm__(".globl _tcg_" #name "\n_tcg_" #name \
          ":\n"                                \
          "  jmp *_tcg_real_" #name "\n");
TCG_EXPORTS(X)
#undef X

bool tcgLoadRealVersion() {
  char path[MAX_PATH];
  UINT n = GetSystemDirectoryA(path, MAX_PATH);
  if (n == 0 || n > MAX_PATH - 16) return false;
  lstrcatA(path, "\\version.dll");
  HMODULE real = LoadLibraryA(path);
  if (!real) return false;
#define X(name) tcg_real_##name = reinterpret_cast<void*>(GetProcAddress(real, #name));
  TCG_EXPORTS(X)
#undef X
  return tcg_real_GetFileVersionInfoA && tcg_real_VerQueryValueA;
}
