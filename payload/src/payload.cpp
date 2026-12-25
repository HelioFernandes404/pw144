// Payload entry: a worker thread connects to the Daemon (TCP 127.0.0.1:$TCG_PAYLOAD_PORT,
// docs/protocol/payload.md), queues commands, and runs them on the Client's UI thread through a
// subclassed window procedure. Dormant (pure VERSION.dll proxy) when the port is not set.
#include <winsock2.h>  // must precede windows.h

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "game.h"

bool tcgLoadRealVersion();

namespace {

constexpr UINT kRunMessage = WM_APP + 0x54;
constexpr UINT kProbeMessage = WM_APP + 0x55;
constexpr UINT kHoldMessage = WM_APP + 0x56;
constexpr DWORD kHoldIntervalMs = 2;
constexpr DWORD kStateEveryMs = 25;  // state frame to the Daemon (also sent when a command finishes)
constexpr DWORD kPollMs = 1;         // socket poll: a command waits at most this long
constexpr std::uint8_t kHello = 1, kCommand = 2, kState = 3;
constexpr int kProtocol = 1;

CRITICAL_SECTION gLock;
std::deque<std::string> gQueue;  // command lines "<seq>\t<verb>\t<args...>"
volatile LONG gChallengeVisible = 0;
volatile LONG gReady = 0;  // build verified on the UI thread
volatile LONG gHoldSub = -1;
volatile LONG gHoldRun = 0;
volatile LONG gHoldPending = 0;
HANDLE gHoldThread = nullptr;
std::uint64_t gLastSeq = 0;
std::string gLastError;
std::string gLastResult;  // text result of the last command that has one (probe)
HWND gWindow = nullptr;
WNDPROC gOriginal = nullptr;

void lock() { EnterCriticalSection(&gLock); }
void unlock() { LeaveCriticalSection(&gLock); }

std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= s.size()) {
    std::size_t tab = s.find('\t', start);
    if (tab == std::string::npos) tab = s.size();
    out.push_back(s.substr(start, tab - start));
    start = tab + 1;
  }
  return out;
}

DWORD WINAPI holdLoop(LPVOID) {
  while (InterlockedCompareExchange(&gHoldRun, 1, 1)) {
    int sub = InterlockedCompareExchange(&gHoldSub, -1, -1);
    // At most one pending message: the UI thread clears it per pump iteration (one per frame).
    if (sub >= 0 && gWindow && InterlockedExchange(&gHoldPending, 1) == 0) {
      if (!PostMessageA(gWindow, kHoldMessage, static_cast<WPARAM>(sub), 0)) InterlockedExchange(&gHoldPending, 0);
    }
    Sleep(kHoldIntervalMs);
  }
  return 0;
}

void runOne() {
  std::string line;
  lock();
  if (!gQueue.empty()) {
    line = gQueue.front();
    gQueue.pop_front();
  }
  bool more = !gQueue.empty();
  unlock();
  if (line.empty()) return;
  auto f = split(line);
  std::string error;
  bool ok = false;
  const std::string& verb = f.size() > 1 ? f[1] : std::string();
  auto arg = [&](std::size_t i) -> const char* { return i < f.size() ? f[i].c_str() : ""; };
  if (!gReady)
    error = "payload not ready";
  else if (verb == "moveto" && f.size() >= 5)
    ok = tcg::payload::moveTo(std::strtof(arg(2), nullptr), std::strtof(arg(3), nullptr), std::strtof(arg(4), nullptr), error);
  else if (verb == "flyto" && f.size() >= 5)
    ok = tcg::payload::flyTo(std::strtof(arg(2), nullptr), std::strtof(arg(3), nullptr), std::strtof(arg(4), nullptr), error);
  else if (verb == "gather" && f.size() >= 3)
    ok = tcg::payload::gather(static_cast<int>(std::strtol(arg(2), nullptr, 10)), error);
  else if (verb == "select" && f.size() >= 3)
    ok = tcg::payload::selectTarget(static_cast<int>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "attack")
    ok = tcg::payload::normalAttack(error);
  else if (verb == "cast" && f.size() >= 3)
    ok = tcg::payload::castSkill(std::atoi(arg(2)), error);
  else if (verb == "useitem" && f.size() >= 3)
    ok = tcg::payload::useItem(std::atoi(arg(2)), error);
  else if (verb == "mount" && f.size() >= 3)
    ok = tcg::payload::mount(std::atoi(arg(2)), error);
  else if (verb == "dismount")
    ok = tcg::payload::dismount(error);
  else if (verb == "points" && f.size() >= 6)
    ok = tcg::payload::setStatusPoints(std::atoi(arg(2)), std::atoi(arg(3)), std::atoi(arg(4)), std::atoi(arg(5)), error);
  else if (verb == "sit" || verb == "stand")
    ok = tcg::payload::sit(verb == "sit", error);
  else if (verb == "cancelgather")
    ok = tcg::payload::cancelGather(error);
  else if (verb == "rush" && f.size() >= 3)
    ok = tcg::payload::rushFly(std::atoi(arg(2)) != 0, error);
  else if (verb == "pickup" && f.size() >= 3)
    ok = tcg::payload::pickup(static_cast<int>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "market" && f.size() >= 4) {
    std::vector<std::uint32_t> tids;
    for (std::size_t i = 3; i < f.size(); ++i) tids.push_back(static_cast<std::uint32_t>(std::strtoul(arg(i), nullptr, 10)));
    ok = tcg::payload::marketSearch(std::atoi(arg(2)), tids, error);
  } else if (verb == "fly")
    ok = tcg::payload::fly(error);
  else if (verb == "land")
    ok = tcg::payload::land(error);
  else if (verb == "input" && f.size() >= 3)
    ok = tcg::payload::input(static_cast<int>(std::strtol(arg(2), nullptr, 10)), error);
  else if (verb == "hold" && f.size() >= 3) {
    int sub = static_cast<int>(std::strtol(arg(2), nullptr, 10));
    if (sub < 0 || sub > 9) {
      InterlockedExchange(&gHoldSub, -1);
      InterlockedExchange(&gHoldRun, 0);
      InterlockedExchange(&gHoldPending, 0);
      if (gHoldThread) {
        WaitForSingleObject(gHoldThread, 100);
        CloseHandle(gHoldThread);
        gHoldThread = nullptr;
      }
      ok = sub == -1;
      if (!ok) error = "hold needs 0..9 or -1";
    } else {
      InterlockedExchange(&gHoldSub, sub);
      if (!gHoldThread) {
        InterlockedExchange(&gHoldRun, 1);
        gHoldThread = CreateThread(nullptr, 0, holdLoop, nullptr, 0, nullptr);
        if (!gHoldThread) {
          InterlockedExchange(&gHoldRun, 0);
          error = "hold thread failed";
        }
      }
      ok = gHoldThread != nullptr;
    }
  } else if (verb == "npcbuy" && f.size() >= 5)
    ok = tcg::payload::npcBuy(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), std::atoi(arg(3)), std::atoi(arg(4)),
                              error);
  else if (verb == "boothsell" && f.size() >= 7 && (f.size() - 3) % 4 == 0) {
    // boothsell <crc> then groups of <tid> <booth slot> <pack slot> <count>
    std::vector<tcg::payload::BoothSellEntry> items;
    for (std::size_t i = 3; i + 3 < f.size(); i += 4)
      items.push_back({static_cast<std::uint32_t>(std::strtoul(arg(i), nullptr, 0)),
                       static_cast<std::uint16_t>(std::atoi(arg(i + 1))), static_cast<std::uint16_t>(std::atoi(arg(i + 2))),
                       static_cast<std::uint32_t>(std::strtoul(arg(i + 3), nullptr, 0))});
    ok = tcg::payload::boothSell(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), items, error);
  } else if (verb == "boothbuy" && f.size() >= 6)  // <crc> <tid> <booth slot> <count>
    ok = tcg::payload::boothBuy(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)),
                                static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), std::atoi(arg(4)),
                                std::atoi(arg(5)), error);
  else if (verb == "npcsell" && f.size() >= 6)  // <item tid> <pack slot> <count> <unit price>
    ok = tcg::payload::npcSell(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), std::atoi(arg(3)), std::atoi(arg(4)),
                               std::atoi(arg(5)), error);
  else if (verb == "pvp" && f.size() >= 3)  // 1 on, 0 off
    ok = tcg::payload::pvpMode(std::atoi(arg(2)) != 0, error);
  else if (verb == "stone" && f.size() >= 5)  // <pack slot> <item tid> <waypoint id>
    ok = tcg::payload::stoneTeleport(std::atoi(arg(2)), static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)),
                                     static_cast<std::uint32_t>(std::strtoul(arg(4), nullptr, 0)), error);
  else if (verb == "flyfuel" && f.size() >= 4)  // flyfuel <pack slot> <count>
    ok = tcg::payload::flyFuel(std::atoi(arg(2)), static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), error);
  else if (verb == "npchello" && f.size() >= 3)
    ok = tcg::payload::npcHello(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "taskaccept" && f.size() >= 3)
    ok = tcg::payload::taskAccept(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "taskreturn" && f.size() >= 4)
    ok = tcg::payload::taskReturn(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)),
                                  static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), error);
  else if (verb == "taskfinish" && f.size() >= 4)  // <task> <0-based reward>
    ok = tcg::payload::taskFinish(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)),
                                  static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), error);
  else if (verb == "learnskill" && f.size() >= 3)
    ok = tcg::payload::learnSkill(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "eventbuy" && f.size() >= 5)  // <tid> <record of gshop1.data> <price slot>: spends Gold Evento
    ok = tcg::payload::eventBuy(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)),
                                static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)),
                                static_cast<std::uint32_t>(std::strtoul(arg(4), nullptr, 0)), error);
  else if (verb == "hatch" && f.size() >= 4)  // <pack slot> <egg tid>
    ok = tcg::payload::petHatch(std::atoi(arg(2)), static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), error);
  else if (verb == "transmit" && f.size() >= 3)
    ok = tcg::payload::transmit(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "teaminvite" && f.size() >= 3)
    ok = tcg::payload::teamInvite(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)), error);
  else if (verb == "teamagree" && f.size() >= 4)
    ok = tcg::payload::teamAgree(static_cast<std::uint32_t>(std::strtoul(arg(2), nullptr, 0)),
                                 static_cast<std::uint32_t>(std::strtoul(arg(3), nullptr, 0)), error);
  else if (verb == "teamleave")
    ok = tcg::payload::teamLeave(error);
  else if (verb == "bankopen")
    ok = tcg::payload::bankOpen(error);
  else if (verb == "bankswap" && f.size() >= 5)
    ok = tcg::payload::bankSwap(std::atoi(arg(2)), std::atoi(arg(3)), std::atoi(arg(4)), error);
  else if (verb == "bagmove" && f.size() >= 5)
    ok = tcg::payload::bagMove(std::atoi(arg(2)), std::atoi(arg(3)), std::atoi(arg(4)), error);
  else if (verb == "revive")
    ok = tcg::payload::reviveInTown(error);
  else if (verb == "jump")
    ok = tcg::payload::jump(error);
  else if (verb == "probe" && f.size() >= 5) {
    std::string r;
    ok = tcg::payload::probe(std::strtof(arg(2), nullptr), std::strtof(arg(3), nullptr), std::strtof(arg(4), nullptr), r, error);
    lock();
    gLastResult = r;
    unlock();
  } else if (verb == "loginstate") {
    std::string r;
    ok = tcg::payload::loginState(arg(2), r, error);
    lock();
    gLastResult = r;
    unlock();
  } else if (verb == "stop")
    ok = tcg::payload::stopMove(error);
  else if (verb == "settext" && f.size() >= 4)
    ok = tcg::payload::setItemText(arg(2), arg(3), arg(4), error);
  else if (verb == "maprequest" && f.size() >= 6)
    ok = tcg::payload::requestMapMines(std::atoi(arg(2)), std::atoi(arg(3)), std::atoi(arg(4)), std::atoi(arg(5)), error);
  else if (verb == "captcha" && f.size() >= 5)
    ok = tcg::payload::challengeImage(arg(2), std::atoi(arg(3)), std::atoi(arg(4)), error);
  else if (verb == "command" && f.size() >= 4)
    ok = tcg::payload::dialogCommand(arg(2), arg(3), error);
  else
    error = "bad command";
  lock();
  gLastSeq = std::strtoull(arg(0), nullptr, 10);
  gLastError = ok ? std::string() : verb + ": " + error;
  unlock();
  // One command per message: SetItemText and OnCommand never share a frame.
  if (more) PostMessageA(gWindow, kRunMessage, 0, 0);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == kRunMessage) {
    runOne();
    return 0;
  }
  if (msg == kHoldMessage) {
    InterlockedExchange(&gHoldPending, 0);
    std::string why;
    tcg::payload::input(static_cast<int>(wp), why);
    return 0;
  }
  if (msg == kProbeMessage) {
    if (!gReady) {
      std::string why;
      if (tcg::payload::verifyBuild(why))
        InterlockedExchange(&gReady, 1);
      else {
        lock();
        gLastError = "verify: " + why;
        unlock();
      }
    }
    InterlockedExchange(&gChallengeVisible, tcg::payload::dialogVisible("Win_TC144CaptchaMina") ? 1 : 0);
    return 0;
  }
  return CallWindowProcA(gOriginal, hwnd, msg, wp, lp);
}

struct Found {
  HWND hwnd = nullptr;
  long area = 0;
};

BOOL CALLBACK enumWindows(HWND hwnd, LPARAM lp) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
  RECT r;
  GetClientRect(hwnd, &r);
  long area = (r.right - r.left) * (r.bottom - r.top);
  auto* f = reinterpret_cast<Found*>(lp);
  if (area > f->area) *f = {hwnd, area};
  return TRUE;
}

bool hookWindow() {
  Found f;
  EnumWindows(enumWindows, reinterpret_cast<LPARAM>(&f));
  if (!f.hwnd || f.area < 320 * 200) return false;
  gWindow = f.hwnd;
  gOriginal = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(gWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(windowProc)));
  return gOriginal != nullptr;
}

bool sendFrame(SOCKET s, std::uint8_t type, const std::string& body) {
  std::uint32_t len = static_cast<std::uint32_t>(body.size() + 1);
  std::string frame(reinterpret_cast<const char*>(&len), 4);
  frame += static_cast<char>(type);
  frame += body;
  std::size_t done = 0;
  while (done < frame.size()) {
    int n = send(s, frame.data() + done, static_cast<int>(frame.size() - done), 0);
    if (n <= 0) return false;
    done += static_cast<std::size_t>(n);
  }
  return true;
}

void session(SOCKET s) {
  char hello[128];
  std::snprintf(hello, sizeof hello, "tcg-payload\t%d\t%lu\t0.2.0", kProtocol, GetCurrentProcessId());
  if (!sendFrame(s, kHello, hello)) return;
  u_long nonblocking = 1;
  ioctlsocket(s, FIONBIO, &nonblocking);
  std::string buffer;
  DWORD nextState = 0;
  unsigned long long sentSeq = 0;
  for (;;) {
    char chunk[4096];
    int n = recv(s, chunk, sizeof chunk, 0);
    if (n == 0) return;
    if (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK) return;
    if (n > 0) buffer.append(chunk, static_cast<std::size_t>(n));
    while (buffer.size() >= 5) {
      std::uint32_t len;
      std::memcpy(&len, buffer.data(), 4);
      if (len == 0 || len > (1u << 20)) return;
      if (buffer.size() < 4 + len) break;
      std::uint8_t type = static_cast<std::uint8_t>(buffer[4]);
      std::string body = buffer.substr(5, len - 1);
      buffer.erase(0, 4 + len);
      if (type == kCommand && gWindow) {
        lock();
        gQueue.push_back(body);
        while (gQueue.size() > 64) gQueue.pop_front();
        unlock();
        PostMessageA(gWindow, kRunMessage, 0, 0);
      }
    }
    // State every 100 ms, and at once when a command finished (the Daemon waits for its result).
    DWORD now = GetTickCount();
    lock();
    bool done = gLastSeq != sentSeq;
    unlock();
    if (done || static_cast<LONG>(now - nextState) >= 0) {
      nextState = now + kStateEveryMs;
      if (gWindow) PostMessageA(gWindow, kProbeMessage, 0, 0);
      lock();
      char state[768];
      std::snprintf(state, sizeof state, "%ld\t%ld\t%llu\t%s\t%s", gReady, gChallengeVisible,
                    static_cast<unsigned long long>(gLastSeq), gLastError.substr(0, 400).c_str(),
                    gLastResult.substr(0, 200).c_str());
      sentSeq = gLastSeq;
      unlock();
      if (!sendFrame(s, kState, state)) return;
    }
    Sleep(kPollMs);
  }
}

DWORD WINAPI worker(LPVOID) {
  const char* port = std::getenv("TCG_PAYLOAD_PORT");
  if (!port || !*port) return 0;  // dormant: plain VERSION.dll proxy
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 0;
  while (!gWindow && !hookWindow()) Sleep(500);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<u_short>(std::atoi(port)));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  for (;;) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s != INVALID_SOCKET && connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0) session(s);
    if (s != INVALID_SOCKET) closesocket(s);
    Sleep(2000);
  }
}

}  // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(instance);
    InitializeCriticalSection(&gLock);
    if (!tcgLoadRealVersion()) return FALSE;
    HANDLE t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
  }
  return TRUE;
}
