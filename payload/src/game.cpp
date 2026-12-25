#include "game.h"
#include "packets.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "game/navigator_blob.h"
#include "game/offsets.h"

namespace tcg::payload {

namespace off = tcg::offsets;

namespace {

bool readable(std::uint32_t address, std::size_t size) {
  MEMORY_BASIC_INFORMATION mbi{};
  if (!address || VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof mbi) == 0) return false;
  if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
  auto end = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
  return address + size <= end;
}

std::uint32_t u32(std::uint32_t address) {
  return readable(address, 4) ? *reinterpret_cast<volatile std::uint32_t*>(address) : 0;
}

void* host() {
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t pm = game ? u32(game + off::game::player_manager) : 0;
  std::uint32_t h = pm ? u32(pm + off::player_manager::host) : 0;
  if (!h || u32(h) != off::host::vtable) return nullptr;
  return reinterpret_cast<void*>(h);
}

using GetAuiManager = void* (*)();
using GetDialog = void*(__attribute__((thiscall)) *)(void* self, const char* name);
using GetItem = void*(__attribute__((thiscall)) *)(void* dialog, const char* name);
using SetText = void(__attribute__((thiscall)) *)(void* control, const wchar_t* text);
using OnCommand = void(__attribute__((thiscall)) *)(void* self, const char* cmd, void* dialog);
using IsShow = bool(__attribute__((thiscall)) *)(void* dialog);
using Pickup = bool(__attribute__((thiscall)) *)(void* host, int id, int mode);

template <class F>
F slot(void* object, std::uint32_t offset) {
  std::uint32_t vt = u32(reinterpret_cast<std::uint32_t>(object));
  std::uint32_t fn = vt ? u32(vt + offset) : 0;
  return reinterpret_cast<F>(fn);
}

void* auiManager() { return reinterpret_cast<GetAuiManager>(off::functions::get_aui_manager)(); }

void* dialogByName(void* manager, const char* name) {
  auto f = slot<GetDialog>(manager, off::constants::aui_slot::get_dialog);
  return f ? f(manager, name) : nullptr;
}

bool verified = false;

// Map Mine list request (hypothesis until promoted to re/symbols.toml after the live check).
constexpr std::uint32_t kSendPacket = offsets::functions::send_packet;        // ecx = opcode, edx = data, push len; caller pops
constexpr std::uint32_t kServerFeatures = offsets::globals::server_features;  // bit 0x40: map Mines feature
constexpr std::uint32_t kMapMinesOpcode = offsets::constants::map_mines::opcode;

// Combat natives, thiscall on host (re/notes/combat-natives.md, confirmed live).
constexpr std::uint32_t kSelectTarget = offsets::functions::host_select_target;  // bool(int id), RET 4
constexpr std::uint32_t kNormalAttack =
    offsets::functions::host_normal_attack;  // bool(int more_close, int combo, int target, int force), RET 0x10
constexpr std::uint32_t kApplySkill =
    offsets::functions::host_apply_skill;  // bool(int skill, int combo, int target, int force), RET 0x10
constexpr std::uint32_t kUseItem = offsets::functions::host_use_item;  // bool(int pack, int slot, int show_msg), RET 0xc
// C2S through GNET::GamedataSend (copies the buffer into Octets, so a stack buffer is fine).
constexpr std::uint32_t kSendGameData =
    offsets::functions::send_game_data;  // bool __thiscall(ecx=[game+0x20], const void* buf, int len), RET 8
constexpr std::uint32_t kGameNet = 0x20;
using SendGameData = bool(__attribute__((thiscall)) *)(void* net, const void* buf, int len);
constexpr std::uint32_t kHostCanDo =
    offsets::functions::host_can_do;  // bool __thiscall(host, int what), RET 4; 0 = sit (re/notes/combat-natives.md)
constexpr std::uint32_t kHostState = 0x764, kSittingBit = 0x20, kFlyingBit = 0x10;
// 0: may learn the next level of the skill, else why not (re/notes/skills.md), RET 8.
constexpr std::uint32_t kLearnCheck = offsets::functions::host_learn_check;
using LearnCheck = int(__attribute__((thiscall)) *)(void* host, std::uint32_t skill, int unused);
constexpr std::uint32_t kSummonPet = offsets::functions::host_summon_pet;  // bool(int slot), RET 4 (re/notes/pet.md)
constexpr std::uint32_t kRecallPet = offsets::functions::host_recall_pet;  // bool(), RET
using Fn0 = bool(__attribute__((thiscall)) *)(void* host);
using Fn1 = bool(__attribute__((thiscall)) *)(void* host, int);  // natives return bool in al
using Fn3 = bool(__attribute__((thiscall)) *)(void* host, int, int, int);
using Fn4 = bool(__attribute__((thiscall)) *)(void* host, int, int, int, int);

}  // namespace

bool verifyBuild(std::string& why) {
  // Prologues of every function we call, plus the auto-move entry used by the live navigator.
  struct Expect {
    std::uint32_t address;
    const char* name;
  };
  const Expect fns[] = {{off::functions::get_aui_manager, "get_aui_manager"},
                        {off::functions::dialog_get_item, "dialog_get_item"},
                        {off::functions::host_pickup, "host_pickup"},
                        {off::functions::auto_move_xyz, "auto_move_xyz"},
                        {kSendPacket, "send_packet"},
                        {kSelectTarget, "host_select_target"},
                        {kNormalAttack, "host_normal_attack"},
                        {kApplySkill, "host_apply_skill"},
                        {kUseItem, "host_use_item_in_pack"},
                        {kSendGameData, "send_game_data"},
                        {kHostCanDo, "host_can_do"},
                        {kLearnCheck, "host_learn_check"},
                        {kSummonPet, "host_summon_pet"},
                        {kRecallPet, "host_recall_pet"},
                        {offsets::functions::host_cmd_fly, "host_cmd_fly"}};
  for (auto& f : fns) {
    if (!readable(f.address, 16)) {
      why = std::string("not mapped: ") + f.name;
      return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    VirtualQuery(reinterpret_cast<void*>(f.address), &mbi, sizeof mbi);
    if (!(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
      why = std::string("not code: ") + f.name;
      return false;
    }
  }
  // The patched MoveTo body proves this is a prepared build-2457 copy.
  const auto& blob = tcg::embedded::kNavigatorPatch;
  if (!readable(off::patches::navigator_address, blob.size()) ||
      std::memcmp(reinterpret_cast<const void*>(off::patches::navigator_address), blob.data(), blob.size()) != 0) {
    why = "navigator patch missing (not a prepared copy)";
    return false;
  }
  verified = true;
  return true;
}

bool moveTo(float x, float z, float y, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  float vec[3] = {x, y, z};
  std::uint32_t fn = off::functions::auto_move_xyz;
  // ecx = &vec, edx = 0, push 0. Stack cleanup unproven: restore esp ourselves.
  std::uint32_t clobA, clobC, clobD;
  __asm__ volatile(
      "movl %%esp, %%esi\n\t"
      "pushl $0\n\t"
      "call *%%eax\n\t"
      "movl %%esi, %%esp\n\t"
      : "=a"(clobA), "=c"(clobC), "=d"(clobD)
      : "0"(fn), "1"(vec), "2"(0)
      : "esi", "memory", "cc");
  (void)clobA;
  (void)clobC;
  (void)clobD;
  return true;
}

bool gather(int mineId, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  bool ok = reinterpret_cast<Pickup>(off::functions::host_pickup)(h, mineId, 1);
  if (!ok) error = "pickup refused";
  return ok;
}

bool selectTarget(int id, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!reinterpret_cast<Fn1>(kSelectTarget)(h, id)) return (error = "select refused"), false;
  return true;
}

bool normalAttack(std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!reinterpret_cast<Fn4>(kNormalAttack)(h, 0, 0, 0, -1)) return (error = "attack refused"), false;
  return true;
}

bool castSkill(int skill, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!reinterpret_cast<Fn4>(kApplySkill)(h, skill, 0, 0, -1)) return (error = "cast refused"), false;
  return true;
}

bool useItem(int slot, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!reinterpret_cast<Fn3>(kUseItem)(h, 0, slot, 1)) return (error = "use refused"), false;
  return true;
}

bool mount(int slot, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  auto at = reinterpret_cast<std::uintptr_t>(h);
  if (u32(at + off::host::riding)) return (error = "already riding"), false;
  if (u32(at + kHostState) & kFlyingBit) return (error = "flying"), false;
  std::uint32_t corral = u32(at + off::host::pet_corral);
  if (slot < 0 || slot > 20 || !corral || !u32(corral + off::pet_corral::slots + 4 * static_cast<std::uint32_t>(slot)))
    return (error = "no pet in that slot"), false;
  if (!reinterpret_cast<Fn1>(kSummonPet)(h, slot)) return (error = "summon refused"), false;
  return true;
}

bool dismount(std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!u32(reinterpret_cast<std::uintptr_t>(h) + off::host::riding)) return (error = "not riding"), false;
  if (!reinterpret_cast<Fn0>(kRecallPet)(h)) return (error = "recall refused"), false;
  return true;
}

bool setStatusPoints(int vit, int intel, int str, int agi, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  auto unspent = static_cast<int>(u32(reinterpret_cast<std::uintptr_t>(h) + off::host::unspent_points));
  std::array<unsigned char, 18> pkt{};
  if (!buildStatusPoints(vit, intel, str, agi, unspent, pkt)) return (error = "refused: bad values or over budget"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t net = game ? u32(game + kGameNet) : 0;
  if (!net) return (error = "no net session"), false;
  reinterpret_cast<SendGameData>(kSendGameData)(reinterpret_cast<void*>(net), pkt.data(), static_cast<int>(pkt.size()));
  return true;
}

// Sit (meditate) / stand: C2S 0x2e / 0x2f, as CECSCCommand::Execute case 0 sends them.
bool sit(bool down, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  bool sitting = (u32(reinterpret_cast<std::uintptr_t>(h) + kHostState) & kSittingBit) != 0;
  if (sitting == down) return (error = down ? "already sitting" : "not sitting"), false;
  if (down && !reinterpret_cast<Fn1>(kHostCanDo)(h, 0)) return (error = "cannot sit now"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t net = game ? u32(game + kGameNet) : 0;
  if (!net) return (error = "no net session"), false;
  const unsigned char pkt[2] = {static_cast<unsigned char>(down ? 0x2e : 0x2f), 0};
  reinterpret_cast<SendGameData>(kSendGameData)(reinterpret_cast<void*>(net), pkt, 2);
  return true;
}

bool rushFly(bool on, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  auto base = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(h));
  constexpr std::uint32_t kFlying = 0x10, kDead = 0x80;
  std::uint32_t state = u32(base + kHostState);
  if (!(state & kFlying) || (state & kDead)) return (error = "not flying"), false;
  bool isOn =
      readable(base + off::host::rush_fly, 1) && *reinterpret_cast<volatile std::uint8_t*>(base + off::host::rush_fly) != 0;
  if (isOn == on) return true;
  if (on && static_cast<std::int32_t>(u32(base + off::host::rush_cooldown)) > 0) return (error = "cooling down"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t net = game ? u32(game + kGameNet) : 0;
  if (!net) return (error = "no net session"), false;
  const auto pkt = buildRushFly(on);
  reinterpret_cast<SendGameData>(kSendGameData)(reinterpret_cast<void*>(net), pkt.data(), static_cast<int>(pkt.size()));
  return true;
}

bool pickup(int itemId, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  bool ok = reinterpret_cast<Pickup>(off::functions::host_pickup)(h, itemId, 0);  // mode 0: ground item
  if (!ok) error = "pickup refused";
  return ok;
}

// C2S 0x04 {u16 4, u32 0}: revive in the nearest town, what PlayerAPI.ReviveInTown (0x8513e0 ->
// 0x5cab40) sends. Only while dead (host state bit 7).
bool reviveInTown(std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!(u32(reinterpret_cast<std::uintptr_t>(h) + kHostState) & 0x80)) return (error = "not dead"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t net = game ? u32(game + kGameNet) : 0;
  if (!net) return (error = "no net session"), false;
  const unsigned char pkt[6] = {4, 0, 0, 0, 0, 0};
  reinterpret_cast<SendGameData>(kSendGameData)(reinterpret_cast<void*>(net), pkt, 6);
  return true;
}

namespace {
bool sendRaw(const unsigned char* pkt, int len, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t net = game ? u32(game + kGameNet) : 0;
  if (!net) return (error = "no net session"), false;
  reinterpret_cast<SendGameData>(kSendGameData)(reinterpret_cast<void*>(net), pkt, len);
  return true;
}
}  // namespace

bool npcBuy(std::uint32_t tid, int index, int count, std::string& error) {
  if (!tid || index < 0 || count <= 0) return (error = "bad npcbuy args"), false;
  // C2S 0x25 service type 1: 6 zero u32, count, then count x {u32 tid, u32 index, u32 count}.
  auto put16 = [](std::vector<unsigned char>& b, std::uint16_t v) {
    b.push_back(static_cast<unsigned char>(v & 0xff));
    b.push_back(static_cast<unsigned char>((v >> 8) & 0xff));
  };
  auto put32 = [](std::vector<unsigned char>& b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xff));
  };
  std::vector<unsigned char> pkt;
  put16(pkt, 0x25);
  put32(pkt, 1);
  put32(pkt, 28 + 12);  // data length: 7 u32 header + one 12-byte entry
  for (int i = 0; i < 6; ++i) put32(pkt, 0);
  put32(pkt, 1);
  put32(pkt, tid);
  put32(pkt, static_cast<std::uint32_t>(index));
  put32(pkt, static_cast<std::uint32_t>(count));
  return sendRaw(pkt.data(), static_cast<int>(pkt.size()), error);
}

bool boothSell(std::uint32_t crc, const std::vector<BoothSellEntry>& items, std::string& error) {
  if (items.empty() || items.size() > 32) return (error = "bad boothsell args"), false;
  for (const auto& i : items)
    if (!i.tid || !i.count) return (error = "bad boothsell entry"), false;
  auto p = buildBoothSell(crc, items);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool flyFuel(int packSlot, std::uint32_t count, std::string& error) {
  if (packSlot < 0 || packSlot > 255 || !count) return (error = "bad flyfuel args"), false;
  auto p = buildFlyFuel(static_cast<std::uint8_t>(packSlot), count);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool cancelGather(std::string& error) {
  auto p = buildCancelAction();
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool boothBuy(std::uint32_t crc, std::uint32_t tid, int boothSlot, int count, std::string& error) {
  if (!crc || !tid || boothSlot < 0 || boothSlot > 255 || count <= 0) return (error = "bad boothbuy args"), false;
  auto p = buildBoothBuy(crc, tid, static_cast<std::uint16_t>(boothSlot), static_cast<std::uint32_t>(count));
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool npcSell(std::uint32_t tid, int slot, int count, int price, std::string& error) {
  if (!tid || slot < 0 || slot > 255 || count <= 0 || price < 0) return (error = "bad npcsell args"), false;
  auto p =
      buildNpcSell(tid, static_cast<std::uint32_t>(slot), static_cast<std::uint32_t>(count), static_cast<std::uint32_t>(price));
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool pvpMode(bool on, std::string& error) {
  auto p = buildPvp(on);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool stoneTeleport(int slot, std::uint32_t tid, std::uint32_t waypoint, std::string& error) {
  if (slot < 0 || slot > 255 || !tid || !waypoint) return (error = "bad stone args"), false;
  auto p = buildStoneTeleport(static_cast<std::uint16_t>(slot), tid, waypoint);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool teamInvite(std::uint32_t player, std::string& error) {
  if (!player || player > 0x7fffffff) return (error = "not a player id"), false;
  auto p = buildTeamInvite(player);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool teamAgree(std::uint32_t inviter, std::uint32_t sequence, std::string& error) {
  if (!inviter || inviter > 0x7fffffff) return (error = "not a player id"), false;
  auto p = buildTeamAgree(inviter, sequence);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool teamLeave(std::string& error) {
  auto p = buildTeamLeave();
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool npcHello(std::uint32_t npcId, std::string& error) {
  auto p = buildNpcHello(npcId);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool taskAccept(std::uint32_t task, std::string& error) {
  auto p = buildTaskAccept(task);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool taskReturn(std::uint32_t task, std::uint32_t choice, std::string& error) {
  auto p = buildTaskReturn(task, choice);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool taskFinish(std::uint32_t task, std::uint32_t choice, std::string& error) {
  if (!task || task > 0xffff || choice > 0xff) return (error = "bad taskfinish args"), false;
  auto p = buildTaskFinish(static_cast<std::uint16_t>(task), static_cast<std::uint8_t>(choice));
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool learnSkill(std::uint32_t skill, std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!skill) return (error = "bad skill"), false;
  if (int why = reinterpret_cast<LearnCheck>(kLearnCheck)(h, skill, 0); why != 0) {
    char text[40];
    std::snprintf(text, sizeof text, "cannot learn: %d", why);
    return (error = text), false;
  }
  auto p = buildLearnSkill(skill);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool eventBuy(std::uint32_t tid, std::uint32_t record, std::uint32_t priceSlot, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  if (!tid || priceSlot > 3) return (error = "bad eventbuy args"), false;
  auto p = buildEventBuy(tid, record, priceSlot);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool petHatch(int slot, std::uint32_t tid, std::string& error) {
  if (slot < 0 || slot > 255 || !tid) return (error = "bad hatch args"), false;
  auto p = buildPetHatch(static_cast<std::uint32_t>(slot), tid);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool transmit(std::uint32_t index, std::string& error) {
  auto p = buildTransmit(index);
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool bankOpen(std::string& error) {
  auto p = buildBankOpen();
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool bankSwap(int where, int bankSlot, int packSlot, std::string& error) {
  if (where < 3 || where > 7 || bankSlot < 0 || bankSlot > 255 || packSlot < 0 || packSlot > 255)
    return (error = "bad bankswap args"), false;
  auto p =
      buildBankSwap(static_cast<std::uint8_t>(where), static_cast<std::uint8_t>(bankSlot), static_cast<std::uint8_t>(packSlot));
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool bagMove(int from, int to, int count, std::string& error) {
  if (from < 0 || from > 255 || to < 0 || to > 255 || from == to || count < 1 || count > 255)
    return (error = "bad bagmove args"), false;
  auto p = buildBagMove(static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to), static_cast<std::uint8_t>(count));
  return sendRaw(p.data(), static_cast<int>(p.size()), error);
}

bool stopMove(std::string& error) { return dialogCommand("Win_AutoMove", "Stop", error); }

bool setItemText(const char* dialog, const char* item, const char* utf8Text, std::string& error) {
  if (!verified) return (error = "unverified build"), false;
  void* m = auiManager();
  void* d = m ? dialogByName(m, dialog) : nullptr;
  if (!d) return (error = std::string("no dialog ") + dialog), false;
  void* c = reinterpret_cast<GetItem>(off::functions::dialog_get_item)(d, item);
  if (!c) return (error = std::string("no item ") + item), false;
  auto set = slot<SetText>(c, off::constants::aui_slot::control_set_text);
  if (!set) return (error = "no SetText"), false;
  wchar_t wide[256];
  int n = MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, wide, 255);
  if (n <= 0) return (error = "text conversion"), false;
  wide[255] = 0;
  set(c, wide);
  return true;
}

bool dialogCommand(const char* dialog, const char* command, std::string& error) {
  if (!verified) return (error = "unverified build"), false;
  void* m = auiManager();
  void* d = m ? dialogByName(m, dialog) : nullptr;
  if (!d) return (error = std::string("no dialog ") + dialog), false;
  auto cmd = slot<OnCommand>(m, off::constants::aui_slot::on_command);
  if (!cmd) return (error = "no OnCommand"), false;
  cmd(m, command, d);
  return true;
}

bool dialogVisible(const char* dialog) {
  if (!verified) return false;
  void* m = auiManager();
  void* d = m ? dialogByName(m, dialog) : nullptr;
  if (!d) return false;
  auto f = slot<IsShow>(d, off::constants::aui_slot::dialog_is_show);
  return f && f(d);
}

namespace {
using LockRect = bool(__attribute__((thiscall)) *)(void* tex, int mip, void** data, int* pitch, int pad0, int pad1);
using UnlockRect = bool(__attribute__((thiscall)) *)(void* tex);

// Wine maps the Unix root at Z:. Core passes an absolute Host path; Windows fopen needs Z:\...
std::string winePath(const std::string& path) {
  if (path.empty() || path[0] != '/') return path;
  std::string out = "Z:";
  for (char c : path) out += c == '/' ? '\\' : c;
  return out;
}

bool writePpm(const std::string& path, int width, int height, const std::vector<unsigned char>& rgb, std::string& error) {
  const std::string finalPath = winePath(path);
  const std::string tmpPath = finalPath + ".tmp";
  FILE* f = std::fopen(tmpPath.c_str(), "wb");
  if (!f) return (error = "cannot open " + path), false;
  bool ok = std::fprintf(f, "P6\n%d %d\n255\n", width, height) > 0 && std::fwrite(rgb.data(), 1, rgb.size(), f) == rgb.size();
  if (std::fclose(f) != 0) ok = false;
  if (!ok) {
    std::remove(tmpPath.c_str());
    return (error = "challenge image write failed"), false;
  }
  std::remove(finalPath.c_str());
  if (std::rename(tmpPath.c_str(), finalPath.c_str()) != 0) {
    std::remove(tmpPath.c_str());
    return (error = "challenge image rename failed"), false;
  }
  return true;
}

}  // namespace

bool challengeImage(const char* path, int width, int height, std::string& error) {
  if (!verified) return (error = "unverified build"), false;
  if (!path || !*path) return (error = "no image path"), false;
  if (width < 1 || height < 1 || width > 512 || height > 256) return (error = "bad challenge image size"), false;
  void* m = auiManager();
  void* d = m ? dialogByName(m, "Win_TC144CaptchaMina") : nullptr;
  if (!d || u32(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(d))) != off::challenge_dialog::vtable)
    return (error = "no challenge dialog"), false;
  auto show = slot<IsShow>(d, off::constants::aui_slot::dialog_is_show);
  if (show && !show(d)) return (error = "challenge dialog hidden"), false;
  std::uint32_t tex = u32(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(d)) + off::challenge_dialog::image_texture);
  if (!tex || u32(tex) != off::challenge_texture::vtable) return (error = "no challenge texture"), false;
  void* pixels = nullptr;
  int pitch = 0;
  auto lock = reinterpret_cast<LockRect>(off::functions::a3dtexture_lock_rect);
  auto unlock = reinterpret_cast<UnlockRect>(off::functions::a3dtexture_unlock_rect);
  const bool locked = lock(reinterpret_cast<void*>(tex), 0, &pixels, &pitch, 0, 0);
  if (!locked || !pixels || pitch < width * 4) {
    if (locked) unlock(reinterpret_cast<void*>(tex));
    return (error = "challenge texture lock failed"), false;
  }
  std::vector<unsigned char> rgb(static_cast<std::size_t>(width) * height * 3);
  bool ok = true;
  for (int y = 0; y < height && ok; ++y) {
    const std::uint32_t row = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pixels)) +
                              static_cast<std::uint32_t>(y) * static_cast<std::uint32_t>(pitch);
    if (!readable(row, static_cast<std::size_t>(width) * 4)) {
      error = "challenge pixels unreadable";
      ok = false;
      break;
    }
    const auto* src = reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row)));
    for (int x = 0; x < width; ++x) {
      const std::uint32_t p = src[x];  // D3D A8R8G8B8
      const std::size_t at = (static_cast<std::size_t>(y) * width + x) * 3;
      rgb[at] = static_cast<unsigned char>((p >> 16) & 0xff);
      rgb[at + 1] = static_cast<unsigned char>((p >> 8) & 0xff);
      rgb[at + 2] = static_cast<unsigned char>(p & 0xff);
    }
  }
  unlock(reinterpret_cast<void*>(tex));
  if (!ok) return false;
  return writePpm(path, width, height, rgb, error);
}

namespace {
int i32(std::uint32_t address) { return static_cast<int>(u32(address)); }
int u8(std::uint32_t address) { return readable(address, 1) ? *reinterpret_cast<volatile std::uint8_t*>(address) : 0; }

// Index of the character called `role` (case-insensitive, as the Client compares it); -1 if absent.
int roleIndex(std::uint32_t ui, int count, const char* role) {
  wchar_t wanted[64];
  int n = MultiByteToWideChar(CP_UTF8, 0, role, -1, wanted, 64) - 1;  // without the terminator
  if (n <= 0) return -1;
  std::uint32_t roles = u32(ui + off::login_ui::roles);
  for (int i = 0; roles && i < count; ++i) {
    std::uint32_t r = roles + static_cast<std::uint32_t>(i) * off::constants::login::role_stride;
    std::uint32_t begin = u32(r + off::login_role::name_begin), end = u32(r + off::login_role::name_end);
    if (end < begin || (end - begin) / 2 != static_cast<std::uint32_t>(n) || !readable(begin, end - begin)) continue;
    if (_wcsnicmp(reinterpret_cast<const wchar_t*>(begin), wanted, static_cast<std::size_t>(n)) == 0) return i;
  }
  return -1;
}
}  // namespace

bool loginState(const char* role, std::string& result, std::string& error) {
  if (!verified) return (error = "unverified build"), false;
  std::uint32_t game = u32(off::globals::game);
  std::uint32_t run = game ? u32(game + off::game::player_manager) : 0;
  std::uint32_t holder = run ? u32(run + off::player_manager::ui_holder) : 0;
  std::uint32_t ui = holder ? u32(holder + off::ui_holder::manager) : 0;
  if (!ui) return (error = "no UI manager"), false;
  if (u32(holder + off::ui_holder::kind) != 0) return (result = "login 0"), true;  // in-game UI

  namespace dl = off::login_dialogs;
  auto list = reinterpret_cast<std::uint32_t>(dialogByName(reinterpret_cast<void*>(ui), "Win_LoginServerList"));
  std::uint32_t box = list ? u32(list + dl::server_listbox) : 0;
  std::uint32_t select = u32(ui + off::login_ui::select_dialog);
  int roles = i32(ui + off::login_ui::role_count);
  if (roles < 0 || roles > 64) roles = 0;
  char buf[160];
  std::snprintf(
      buf, sizeof buf, "login 1 %d %d %d %d %d %d %d %d %d %d %d %d %d %d", dialogVisible("Win_LoginServerList") ? 1 : 0,
      box ? i32(box + dl::listbox_cur) : -1, box ? i32(box + dl::listbox_count) : 0, i32(off::globals::login_selected_server),
      dialogVisible("Win_Login") ? 1 : 0, dialogVisible("Win_LoginWait") ? 1 : 0, dialogVisible("Win_PwdHint") ? 1 : 0,
      dialogVisible("Win_Manage") ? 1 : 0, u8(ui + off::login_ui::roles_ready), roles, i32(ui + off::login_ui::selected_role),
      u8(ui + off::login_ui::entering), roleIndex(ui, roles, role), select ? i32(select + dl::select_page) : 0);
  result = buf;
  return true;
}

bool requestMapMines(int xMin, int zMin, int xMax, int zMax, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  if (!(u32(kServerFeatures) & 0x40)) return (error = "server has no map Mines feature"), false;
  unsigned char buf[10] = {1, 1};
  const int v[4] = {xMin, zMin, xMax, zMax};
  for (int i = 0; i < 4; ++i) {
    buf[2 + 2 * i] = static_cast<unsigned char>(v[i] & 0xff);
    buf[3 + 2 * i] = static_cast<unsigned char>((v[i] >> 8) & 0xff);
  }
  std::uint32_t fn = kSendPacket, clobA, clobC, clobD;
  __asm__ volatile(
      "movl %%esp, %%esi\n\t"
      "pushl $10\n\t"
      "call *%%eax\n\t"
      "movl %%esi, %%esp\n\t"
      : "=a"(clobA), "=c"(clobC), "=d"(clobD)
      : "0"(fn), "1"(kMapMinesOpcode), "2"(buf)
      : "esi", "memory", "cc");
  (void)clobA;
  (void)clobC;
  (void)clobD;
  return true;
}

// Market search ("Procurar nas lojas", TC144 busca; re/notes/market-search.md): C2S opcode 0x450
// {u8 1, u8 mode (1 selling, 2 buying), u8 seq, u8 n, n x u32 tid} through send_packet. The Client's
// handler (0xa5ae90) only accepts a reply whose seq and mode match its globals, so they are set first.
bool marketSearch(int mode, const std::vector<std::uint32_t>& tids, std::string& error) {
  namespace mk = offsets::constants::market;
  constexpr std::uint32_t kOpcode = mk::opcode, kMode = off::globals::market_mode, kSeq = off::globals::market_seq,
                          kPending = off::globals::market_pending;
  if (!verified || !host()) return (error = "not in world"), false;
  if (!(u32(kServerFeatures) & mk::feature_bit)) return (error = "server has no market search feature"), false;
  if ((mode != 1 && mode != 2) || tids.empty() || tids.size() > mk::max_items) return (error = "bad mode or item list"), false;
  auto* seq = reinterpret_cast<volatile unsigned char*>(kSeq);
  *seq = static_cast<unsigned char>(*seq + 1);
  *reinterpret_cast<volatile std::uint32_t*>(kMode) = static_cast<std::uint32_t>(mode);
  *reinterpret_cast<volatile unsigned char*>(kPending) = 0;
  *reinterpret_cast<volatile std::int32_t*>(off::globals::market_state) = 0;  // 2 (or 5) again only for this reply
  unsigned char buf[4 + 4 * mk::max_items] = {1, static_cast<unsigned char>(mode), *seq, static_cast<unsigned char>(tids.size())};
  for (std::size_t i = 0; i < tids.size(); ++i) std::memcpy(buf + 4 + 4 * i, &tids[i], 4);
  std::uint32_t len = static_cast<std::uint32_t>(4 + 4 * tids.size());
  std::uint32_t fn = kSendPacket, clobA, clobC, clobD;
  __asm__ volatile(
      "movl %%esp, %%esi\n\t"
      "pushl %[len]\n\t"
      "call *%%eax\n\t"
      "movl %%esi, %%esp\n\t"
      : "=a"(clobA), "=c"(clobC), "=d"(clobD)
      : "0"(fn), "1"(kOpcode), "2"(buf), [len] "g"(len)
      : "esi", "memory", "cc");
  (void)clobA;
  (void)clobC;
  (void)clobD;
  return true;
}

// Game run: [[0x10a7bcc] + 0x1c]; world = [run + 0x14]; host message queue = [run + 0x68] + 8
// (re/notes/movement.md).
namespace {
constexpr std::uint32_t kRunOffset = 0x1c, kRunWorld = 0x14, kRunMsgQueue = 0x68, kWorldWater = 0xc;
constexpr std::uint32_t kPostMessage = 0x8253d0;   // thiscall(queue, const ECMSG*), RET 4
constexpr std::uint32_t kVertRayTrace = 0x4674a0;  // ecx = &pos, edx = &hit, push &normal, xmm3 = length; caller pops
constexpr std::uint32_t kWaterHeight = 0xbd03e0;   // thiscall(water, const vec3*), RET 4, float in xmm0
constexpr std::uint32_t kMsgJump = 0x121;
constexpr std::uint32_t kStateFlyingBit = 0x10;
std::uint32_t gameRun() {
  std::uint32_t game = u32(off::globals::game);
  return game ? u32(game + kRunOffset) : 0;
}
bool postMessage(const std::uint32_t (&msg)[9], std::string& error) {
  std::uint32_t run = gameRun();
  std::uint32_t queue = run ? u32(run + kRunMsgQueue) : 0;
  if (!queue) return (error = "no message queue"), false;
  using Post = void(__attribute__((thiscall))*)(void* q, const void* m);
  reinterpret_cast<Post>(kPostMessage)(reinterpret_cast<void*>(queue + 8), msg);
  return true;
}
}  // namespace

bool jump(std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  std::uint32_t msg[9] = {kMsgJump, 0, 0, 0, 0, 0, 0, 0, 0};  // as the space bar (0x462200) posts it; the queue copies 0x24 bytes
  return postMessage(msg, error);
}

// The flight toggle the Client's fly key uses: a use-item C2S for equip slot 12; the server
// answers with S2C 0x3c / 0x3d, which post ECMSG 0x170 (re/notes/flight.md).
static bool cmdFly(void* h, std::string& error) {
  // thiscall with one unused stack dword (RET 4; callers push a dummy, e.g. 0x4d0c1b).
  if (!reinterpret_cast<Fn1>(offsets::functions::host_cmd_fly)(h, 0))
    return (error = "fly refused (no flying item, or busy)"), false;
  return true;
}

bool fly(std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (u32(reinterpret_cast<std::uintptr_t>(h) + kHostState) & kStateFlyingBit) return (error = "already flying"), false;
  return cmdFly(h, error);
}

// The Client's move work with a 3D destination (type 1). No message of the Client asks for it, so this
// does what its go-to handler 0x4ea280 does for types 0 and 5 (re/notes/flight.md).
bool flyTo(float x, float z, float y, std::string& error) {
  constexpr std::uint32_t kFindWork = offsets::functions::work_find;           // work* thiscall(manager, id, 2 unused), RET 0xc
  constexpr std::uint32_t kCreateWork = offsets::functions::work_create;       // work* thiscall(manager, id), RET 4
  constexpr std::uint32_t kCanStartWork = offsets::functions::work_can_start;  // bool thiscall(manager, id, 1 unused), RET 8
  constexpr std::uint32_t kStartWork = offsets::functions::work_start;         // bool thiscall(manager, slot, work, 0), RET 0xc
  constexpr std::uint32_t kSetDestination =
      offsets::functions::work_move_set_destination;  // void thiscall(work, type, const float[3]), RET 8
  constexpr std::uint32_t kMoveWorkVtable = 0xdeb360;
  constexpr int kMoveWork = 1, kDest3d = 1;
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  auto hostAddress = reinterpret_cast<std::uintptr_t>(h);
  if (!(u32(hostAddress + kHostState) & kStateFlyingBit)) return (error = "not flying"), false;
  if (!reinterpret_cast<Fn1>(kHostCanDo)(h, 1)) return (error = "cannot move now"), false;
  void* manager = reinterpret_cast<void*>(u32(hostAddress + off::host::action_manager));
  if (!manager) return (error = "no work manager"), false;
  using Find = void*(__attribute__((thiscall))*)(void*, int, int, int);
  using Create = void*(__attribute__((thiscall))*)(void*, int);
  using CanStart = bool(__attribute__((thiscall))*)(void*, int, int);
  using Start = bool(__attribute__((thiscall))*)(void*, int, void*, int);
  using SetDestination = void(__attribute__((thiscall))*)(void*, int, const float*);
  const float to[3] = {x, y, z};
  void* work = reinterpret_cast<Find>(kFindWork)(manager, kMoveWork, 0, 0);
  bool isNew = !work;
  if (isNew) {
    if (!reinterpret_cast<CanStart>(kCanStartWork)(manager, kMoveWork, 0)) return (error = "busy"), false;
    work = reinterpret_cast<Create>(kCreateWork)(manager, kMoveWork);
  }
  if (!work || u32(reinterpret_cast<std::uintptr_t>(work)) != kMoveWorkVtable) return (error = "not a move work"), false;
  reinterpret_cast<SetDestination>(kSetDestination)(work, kDest3d, to);
  *reinterpret_cast<unsigned char*>(reinterpret_cast<std::uintptr_t>(work) + 0x64) = 0;  // no "keep this height"
  if (isNew) reinterpret_cast<Start>(kStartWork)(manager, 1, work, 0);
  return true;
}

bool land(std::string& error) {
  void* h = host();
  if (!verified || !h) return (error = "not in world"), false;
  if (!(u32(reinterpret_cast<std::uintptr_t>(h) + kHostState) & kStateFlyingBit)) return (error = "not flying"), false;
  return cmdFly(h, error);
}

bool input(int sub, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  if (sub < 0 || sub > 9) return (error = "sub-code must be 0..9"), false;
  std::uint32_t msg[9] = {0xdd, 0, 0, static_cast<std::uint32_t>(sub), 0, 0, 0, 0, 0};
  return postMessage(msg, error);
}

bool probe(float x, float y, float z, std::string& result, std::string& error) {
  if (!verified || !host()) return (error = "not in world"), false;
  std::uint32_t run = gameRun();
  std::uint32_t world = run ? u32(run + kRunWorld) : 0;
  if (!world) return (error = "no world"), false;
  float pos[3] = {x, y, z}, hit[3] = {0, 0, 0}, normal[3] = {0, 0, 0};
  float length = 1000.0f;
  std::uint32_t fn = kVertRayTrace, ok = 0, clobC, clobD;
  __asm__ volatile(
      "movl %%esp, %%esi\n\t"
      "movss (%%edi), %%xmm3\n\t"
      "pushl %%ebx\n\t"
      "call *%%eax\n\t"
      "movl %%esi, %%esp\n\t"
      : "=a"(ok), "=c"(clobC), "=d"(clobD)
      : "0"(fn), "1"(pos), "2"(hit), "b"(normal), "D"(&length)
      : "esi", "memory", "cc");  // target has no SSE codegen: xmm regs are not ours to lose
  (void)clobC;
  (void)clobD;
  float water = 0;
  std::uint32_t waterObj = u32(world + kWorldWater);
  if (waterObj) {
    std::uint32_t wfn = kWaterHeight, wc, wd, wa;
    __asm__ volatile(
        "movl %%esp, %%esi\n\t"
        "pushl %%edx\n\t"
        "call *%%eax\n\t"
        "movl %%esi, %%esp\n\t"
        "movss %%xmm0, (%%edi)\n\t"
        : "=a"(wa), "=c"(wc), "=d"(wd)
        : "0"(wfn), "1"(waterObj), "2"(pos), "D"(&water)
        : "esi", "memory", "cc");  // target has no SSE codegen: xmm regs are not ours to lose
    (void)wa;
    (void)wc;
    (void)wd;
  }
  char buf[160];
  std::snprintf(buf, sizeof buf, "%d %.3f %.3f %.3f", static_cast<int>(ok & 0xff), static_cast<double>(hit[1]),
                static_cast<double>(normal[1]), static_cast<double>(water));
  result = buf;
  return true;
}

}  // namespace tcg::payload
