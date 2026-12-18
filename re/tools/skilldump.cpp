// Dumps the skill table of the Client's elementskill.dll as JSON lines (run under Wine).
// Uses only the DLL's exported GNET::ElementSkill API (re/notes/skills.md).
//   i686-w64-mingw32-g++ -O2 -static -o skilldump.exe skilldump.cpp
//   wine skilldump.exe 'Z:\path\elementskill.dll' > skills.jsonl
#include <windows.h>

#include <cstdio>
#include <string>

namespace {
using CStr = const wchar_t*(__cdecl*)(unsigned);
using CType = char(__cdecl*)(unsigned);
using CIntIdLevel = int(__cdecl*)(unsigned, int);
using CCreate = void*(__cdecl*)(unsigned, int);
using CVoid = void(__cdecl*)();
using MInt = int(__thiscall*)(void*);
using MBool = bool(__thiscall*)(void*);
using MFloat = float(__thiscall*)(void*, float, float);
using MVoid = void(__thiscall*)(void*);

std::string utf8(const wchar_t* w) {
  if (!w) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) out += c;
  }
  return out;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  HMODULE m = LoadLibraryExA(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (!m) return std::fprintf(stderr, "LoadLibrary failed %lu\n", GetLastError()), 1;
  auto p = [&](const char* n) {
    auto f = GetProcAddress(m, n);
    if (!f) std::fprintf(stderr, "missing %s\n", n);
    return f;
  };
  auto init = reinterpret_cast<CVoid>(p("?InitStaticData@ElementSkill@GNET@@SAXXZ"));
  auto name = reinterpret_cast<CStr>(p("?GetName@ElementSkill@GNET@@SAPB_WI@Z"));
  auto type = reinterpret_cast<CType>(p("?GetType@ElementSkill@GNET@@SADI@Z"));
  auto reqLevel = reinterpret_cast<CIntIdLevel>(p("?GetRequiredLevel@ElementSkill@GNET@@SAHIH@Z"));
  auto create = reinterpret_cast<CCreate>(p("?Create@ElementSkill@GNET@@SAPAV12@IH@Z"));
  auto mp = reinterpret_cast<MInt>(p("?GetMpCost@ElementSkill@GNET@@UAEHXZ"));
  auto cd = reinterpret_cast<MInt>(p("?GetCoolingTime@ElementSkill@GNET@@UAEHXZ"));
  auto exec = reinterpret_cast<MInt>(p("?GetExecuteTime@ElementSkill@GNET@@UAEHXZ"));
  auto target = reinterpret_cast<MInt>(p("?GetTargetType@ElementSkill@GNET@@UAEHXZ"));
  auto range = reinterpret_cast<MInt>(p("?GetRangeType@ElementSkill@GNET@@UAEHXZ"));
  auto maxLevel = reinterpret_cast<MInt>(p("?GetMaxLevel@ElementSkill@GNET@@UAEHXZ"));
  auto cls = reinterpret_cast<MInt>(p("?GetCls@ElementSkill@GNET@@UBEHXZ"));
  auto pray = reinterpret_cast<MFloat>(p("?GetPrayRange@ElementSkill@GNET@@UAEMMM@Z"));
  auto noCombat = reinterpret_cast<MBool>(p("?GetNotuseInCombat@ElementSkill@GNET@@UAE_NXZ"));
  auto destroy = reinterpret_cast<MVoid>(p("?Destroy@ElementSkill@GNET@@QAEXXZ"));
  if (!init || !name || !type || !create || !mp || !destroy) return 1;
  // The exported U* methods are the base-class bodies; each skill overrides them. Call through the
  // object's vtable at the slot the base method has in the exported base vtable.
  auto baseVt = reinterpret_cast<void**>(p("??_7ElementSkill@GNET@@6B@"));
  auto slotOf = [&](void* f) {
    for (int i = 0; i < 200 && baseVt; ++i)
      if (baseVt[i] == f) return i;
    return -1;
  };
  struct Slots {
    int mp, cd, exec, target, range, maxLevel, cls, pray, noCombat;
  } sl{slotOf(reinterpret_cast<void*>(mp)),       slotOf(reinterpret_cast<void*>(cd)),
       slotOf(reinterpret_cast<void*>(exec)),     slotOf(reinterpret_cast<void*>(target)),
       slotOf(reinterpret_cast<void*>(range)),    slotOf(reinterpret_cast<void*>(maxLevel)),
       slotOf(reinterpret_cast<void*>(cls)),      slotOf(reinterpret_cast<void*>(pray)),
       slotOf(reinterpret_cast<void*>(noCombat))};
  std::fprintf(stderr, "slots mp %d cd %d exec %d target %d range %d max %d cls %d pray %d nocombat %d\n", sl.mp, sl.cd,
               sl.exec, sl.target, sl.range, sl.maxLevel, sl.cls, sl.pray, sl.noCombat);
  auto vf = [](void* obj, int slot, void* fallback) {
    return slot < 0 ? fallback : (*reinterpret_cast<void***>(obj))[slot];
  };
  init();
  int maxId = argc > 2 ? std::atoi(argv[2]) : 8000;
  for (unsigned id = 1; id <= static_cast<unsigned>(maxId); ++id) {
    void* s = create(id, 1);
    if (!s) continue;
    auto vmp = reinterpret_cast<MInt>(vf(s, sl.mp, reinterpret_cast<void*>(mp)));
    auto vcd = reinterpret_cast<MInt>(vf(s, sl.cd, reinterpret_cast<void*>(cd)));
    auto vexec = reinterpret_cast<MInt>(vf(s, sl.exec, reinterpret_cast<void*>(exec)));
    auto vtarget = reinterpret_cast<MInt>(vf(s, sl.target, reinterpret_cast<void*>(target)));
    auto vrange = reinterpret_cast<MInt>(vf(s, sl.range, reinterpret_cast<void*>(range)));
    auto vmax = reinterpret_cast<MInt>(vf(s, sl.maxLevel, reinterpret_cast<void*>(maxLevel)));
    auto vcls = reinterpret_cast<MInt>(vf(s, sl.cls, reinterpret_cast<void*>(cls)));
    auto vpray = reinterpret_cast<MFloat>(vf(s, sl.pray, reinterpret_cast<void*>(pray)));
    auto vnc = reinterpret_cast<MBool>(vf(s, sl.noCombat, reinterpret_cast<void*>(noCombat)));
    std::printf(
        "{\"id\":%u,\"name\":\"%s\",\"type\":%d,\"cls\":%d,\"max_level\":%d,\"req_level\":%d,\"mp\":%d,"
        "\"cooldown_ms\":%d,\"execute_ms\":%d,\"target\":%d,\"range_type\":%d,\"range\":%.1f,\"not_in_combat\":%d}\n",
        id, utf8(name(id)).c_str(), type(id), vcls(s), vmax(s), reqLevel ? reqLevel(id, 1) : -1, vmp(s), vcd(s),
        vexec(s), vtarget(s), vrange(s), vpray(s, 0.0f, 0.0f), vnc(s) ? 1 : 0);
    destroy(s);
  }
  return 0;
}
