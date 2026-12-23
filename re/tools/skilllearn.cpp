// Dumps what learning each player skill needs, from the Client's elementskill.dll, as JSON lines (run
// under Wine; re/notes/skills.md, "Learning"). Uses only the exported GNET::ElementSkill API.
//   i686-w64-mingw32-g++ -O2 -static -o skilllearn.exe skilllearn.cpp
//   (ids.txt: one "id class" per line)
//   wine skilllearn.exe 'Z:\path\elementskill.dll' < ids.txt > skill-learning.jsonl
#include <windows.h>

#include <cstdio>
#include <initializer_list>
#include <vector>

namespace {
using IdLevel = int(__cdecl*)(unsigned, int);
// What 0x508e60 passes: level, spirit, money, class, cultivation, form.
struct Learner {
  int level = 150, spirit = 0x7fffffff, money = 0x7fffffff, cls = 0, rank = 0, form = 0, pad[10] = {};
};
using Learn = int(__cdecl*)(unsigned, Learner*, int);
constexpr int kBadRank = 7, kBadJunior = 9;  // LearnCondition results
constexpr int kMax = 10;

struct Skill {
  unsigned id;
  int cls;
  int rank;
};
}  // namespace

int main(int argc, char** argv) {
  HMODULE m = argc > 1 ? LoadLibraryExA(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr;
  if (!m) return std::fprintf(stderr, "LoadLibrary failed %lu\n", GetLastError()), 1;
  auto f = [&](const char* n) {
    auto p = GetProcAddress(m, n);
    if (!p) std::fprintf(stderr, "missing %s\n", n), ExitProcess(1);
    return reinterpret_cast<void*>(p);
  };
  auto fn = [&](const char* n) { return reinterpret_cast<IdLevel>(f(n)); };
  reinterpret_cast<void(__cdecl*)()>(f("?InitStaticData@ElementSkill@GNET@@SAXXZ"))();
  auto level = fn("?GetRequiredLevel@ElementSkill@GNET@@SAHIH@Z"), spirit = fn("?GetRequiredSp@ElementSkill@GNET@@SAHIH@Z"),
       money = fn("?GetRequiredMoney@ElementSkill@GNET@@SAHIH@Z"), book = fn("?GetRequiredBook@ElementSkill@GNET@@SAHIH@Z"),
       setLevel = fn("?SetLevel@ElementSkill@GNET@@SAHIH@Z");
  auto learn = reinterpret_cast<Learn>(f("?LearnCondition@ElementSkill@GNET@@SAHIAAULearnRequirement@2@H@Z"));
  std::vector<Skill> all;
  for (Skill s{}; std::scanf("%u %d", &s.id, &s.cls) == 2;) all.push_back(s);
  auto reason = [&](const Skill& s, int rank, int next) {
    Learner l;
    l.cls = s.cls;
    l.rank = rank;
    return learn(s.id, &l, next);
  };
  for (auto& s : all) {
    s.rank = -1;
    for (int r : {0, 1, 2, 3, 4, 5, 6, 7, 8, 20, 21, 22, 30, 31, 32})
      if (s.rank < 0 && reason(s, r, 1) != kBadRank) s.rank = r;
  }
  for (const auto& s : all) {
    auto why = [&](int rank, int next) { return reason(s, rank, next); };
    int rank = s.rank, max = 0;
    // The skills of its class, all known well enough; not the later ones (rank 20 on), which replace it.
    std::vector<unsigned> mates;
    for (const auto& o : all)
      if (o.id != s.id && o.cls == s.cls && o.rank < 20) mates.push_back(o.id), setLevel(o.id, kMax);
    for (int l = 0; l < kMax && setLevel(s.id, l) >= 0 && why(rank, l + 1) == 0; ++l) max = l + 1;
    setLevel(s.id, 0);
    int check = why(rank, 1);
    std::printf("{\"id\":%u,\"cls\":%d,\"rank\":%d,\"check\":%d,\"needs\":[", s.id, s.cls, rank, check);
    bool first = true;
    for (auto id : mates) {
      if (check != 0) break;
      setLevel(id, 0);
      if (why(rank, 1) == kBadJunior) {
        int need = 1;
        while (need < kMax && (setLevel(id, need), why(rank, 1) == kBadJunior)) ++need;
        std::printf("%s[%u,%d]", first ? "" : ",", id, need), first = false;
      }
      setLevel(id, kMax);
    }
    for (auto id : mates) setLevel(id, 0);
    std::printf("],\"levels\":[");
    for (int l = 1; l <= max; ++l)
      std::printf("%s[%d,%d,%d,%d]", l > 1 ? "," : "", level(s.id, l), spirit(s.id, l), money(s.id, l), book(s.id, l));
    std::puts("]}");
  }
  std::fflush(stdout);
  ExitProcess(0);  // the DLL's teardown crashes
}
