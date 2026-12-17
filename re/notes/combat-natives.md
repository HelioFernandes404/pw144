# Combat natives: PlayerAPI bindings, skills, targets, attribute points (build 2457)

Static analysis only (Ghidra project `/tmp/re/proj`), no live process. Tags: **[v]** = read
from disassembly/decompilation; **[hyp]** = inference, check live. All functions are MSVC
`thiscall` (this in `ecx`, callee pops the stack args, `RET n` checked) unless noted.

```
game    = u32(0x010a7bcc)
host    = u32(u32(game + 0x1c) + 0x28)                 # CECHostPlayer, vtable 0xdeaec0
session = u32(game + 0x20)                             # this of send_game_data
policy  = 0x0108b70c                                   # CECAutoPolicy singleton (static object, vtable 0xe24bdc)
wrapper = u32(policy + 0x24)                           # CECPlayerWrapper; NULL = no wrapper
```

`policy` is a static object, not a pointer. The getter `0x84ac10` returns `&policy`; on first
use it runs a thread-safe static init. `wrapper + 4` = host. Every binding starts with
`wrapper = [0x84ac10() + 0x24]` and fails with "Invalid player wrapper" if that is NULL.

## 1. PlayerAPI registrar (`0x853a00`) [v]

Each entry is `0xc8f400(ecx = "PlayerAPI", edx = name, push fn)`.

| Name | Binding | Name | Binding |
|---|---|---|---|
| StopPolicy | 0x84d0a0 | IsPlayerInSlice | 0x850480 |
| HaveAction | 0x84d2b0 | GetWeaponEndurance | 0x8507a0 |
| AddIdleAction | 0x84d530 | IsDead | 0x850a20 |
| GetItemIndex | 0x84d790 | IsRevivedByOther | 0x850ca0 |
| GetItemCount | 0x84da80 | **AcceptRevive** | **0x850f20** |
| GetPos | 0x84e0e0 | **ReviveByItem** | **0x851150** |
| MoveTo | 0x84e2e0 | ReviveInTown | 0x8513e0 |
| CancelAction | 0x84e5a0 | GetConfigData | 0x852380 |
| SearchTarget | 0x84e7a0 | SetForceAttack | 0x852580 |
| GetSelectedTarget | 0x84ea90 | GetHostOrigPos | 0x852b30 |
| SelectTarget | 0x84ed10 | GetObjectPos | 0x852d30 |
| Unselect | 0x84ef50 | SetInvalidObject | 0x8532c0 |
| NpcCanAttack | 0x84f190 | IsInSanctuary | 0x853500 |
| NormalAttack | 0x84f960 | IsMonsterAttackMe | 0x853780 |
| CastComboSkill | 0x84f440 | MatterCanPickup | 0x84ff00 |
| CastSkill | 0x84f6a0 | Pickup | 0x8501c0 |
| UseItem | 0x84fc80 | | |

PlayerAPI has **no** GetObjProperty, InventoryFull, CheckTargetMonster or Sit binding:
- `GetObjProperty` belongs to `DlgApi` (§7).
- `CheckTargetMonster` and `CheckPlayerIsSitting` are help-script checks (§5, §6).
- "InventoryFull" is a message string (see host-vitals-inventory.md §3).

Lua argument layout seen in all bindings: arg *i* is a 0x38-byte record; its number (double) is
at `+0x30 + 0x38*i` and its bool at the same offset. Ghidra's decompiler drops the
argument-count branches as "unreachable", so read these bindings as disassembly.

## 2. Binding → native call

| Binding (Lua args) | Native call | Preconditions in binding | Lua return |
|---|---|---|---|
| `CastSkill(id, queue=false)` | `wrapper_cast_skill 0x855610(ecx=wrapper, int id, bool queue)`. With queue=0 it calls **`host_apply_skill 0x501290(ecx=host, int skill_id, bool combo=0, int target_id=0, int force=-1)`** → bool [v] | ≥1 arg | bool |
| `CastComboSkill(group, b2, queue)` | `0x855510(ecx=wrapper, int, bool, bool queue)`. With queue=0 it queues a ComboSkillAction, then **`host_apply_combo 0x50df00(ecx=host, int group, bool b2, int force)`** [v] | ≥1 arg | nothing |
| `NormalAttack()` | **`host_normal_attack 0x4e3240(ecx=host, bool more_close=0, bool combo=0, int target_id=0, int force)`** → bool. The binding passes force = `wrapper+0x24 ? 1 : -1` [v] | none | bool |
| `SelectTarget(id)` | `wrapper+0x28 = 0`, then **`host_select_target 0x5107e0(ecx=host, int id)`** → bool [v] | ≥1 arg | nothing |
| `Unselect()` | `wrapper+0x28 = 0`; if `host_can_do(0x12)`, sends C2S 0x08 (2 bytes) [v] | — | nothing |
| `GetSelectedTarget()` | reads `i32(host + 0x59c)` [v] | — | number |
| `SearchTarget()` | `0x854b40(ecx=wrapper, u32* id, u32* tid)` → bool [v] | — | id, tid |
| `NpcCanAttack(id)` | `0x8554b0(ecx=wrapper, id)`: `host_attackable 0x50b1c0(host, id, 0) == 1` and id not in the invalid map `wrapper+0x30` [v] | ≥1 arg | bool |
| `UseItem(slot)` | **`host_use_item_in_pack 0x500280(ecx=host, int pack=0, int slot, bool show_msg=1)`** → bool. On success it queues a 2 s UseItemAction [v] | ≥1 arg | nothing |
| `MatterCanPickup(id, tid)` | `0x8556d0(ecx=wrapper, id, tid)` [v]. Passes when all hold: `policy+0x1c != 0` (pickup mode; mode 2 allows only tid 0xbe4); `host_can_take 0x50d350(ecx=host, tid, dummy)` (RET 8); id not in the invalid map | ≥2 args | bool |
| `IsMonsterAttackMe()` | `u32(wrapper + 0x50) > 0` [v] | — | bool |
| `SetForceAttack(b)` | `u8(wrapper + 0x24) = b` [v] | ≥1 arg | — |
| `AddIdleAction(ms)` | queues an IdleAction (vtable 0xe252d8) of `ms` in the wrapper's script queue (`0x854690`/`0x854770`). There is no native call; it is not "sit" [v] | ≥1 arg | — |

### Native details

`host_apply_skill` `0x501290` (RET 0x10) [v]:
- Skill ids 0xa7 and 0x720 are special-cased to `0x501ad0` / `0x501ba0`.
- Requires `host_can_do(8)` and `!0x50de00()` (a stand-work busy check).
- If combo == 0 it calls `0x50dff0` (clears the combo).
- target = `target_id` or, if 0, `host+0x59c`.
- Looks the skill up with `0x508550(id, 0)` (positive skills, §3), then `0x5086b0` (equip
  skills), then `0x857440`/`0x8578f0`. Not found → returns 0.
- `0x508f80(skill)` returns a cast error code (0 = ok; it checks item, weapon and MP
  requirements through `ElementSkill::Condition`). On error it shows the message through
  `0x5093c0` and returns 0.
- For attack skills (type 1/3): fails if the target is the host itself; otherwise needs
  `host_attackable(target, force) == 1`.
- Then it either casts in range (`0x509770`) or starts a trace work (type 2) toward the target.
- No cooldown check was seen in this function. Check `skill+0x10 == 0` before calling [hyp].

`host_normal_attack` `0x4e3240` (RET 0x10) [v]:
- If work 10 (sit) is running it only sends C2S 0x2f (stand up) and returns 0.
- Otherwise it needs `host_can_do(2)` and `!0x50de00()`. If combo == 0 it calls `0x50dff0`.
- target = arg or `host+0x59c`; force < 0 means "use the global force-attack setting"
  `[[game+0x1c]+0x18]+0x3d`.
- Needs `host_attackable(target, force) == 1`, then calls `0x50ad20(target, force, more_close)`.

`host_select_target` `0x5107e0` (RET 4) [v]:
- Needs `host_can_do(0x12)` and `0x510900(id)`.
- id ≠ 0: writes `host+0x59c = id` and sends C2S 0x02 `{u16 2, u32 id}`. The send is throttled
  by the timer map `0x4c8810(2)` and skipped if `session+0xfc == id`. Returns 1.
- id = 0: sends C2S 0x08 (unselect).

`host_attackable` `0x50b1c0(ecx=host, u32 id, bool force)` (RET 8) [v]:
- Returns 1 = attackable, 0 = not, -1 = invalid or missing.
- NPC branch: `(id & 0xc0000000) == 0x80000000`. Not attackable if `npc+0x254` (owner/master id)
  is the host. Then a kind/faction test: `npc+0xb4` kind (6 monster, 7 pet/summon, 9 = other),
  `npc+0x390` faction id compared with `host+0x684`.
- Fails at once if `host+0xb04 & 0xb` is set.

`host_use_item_in_pack` `0x500280` (RET 0xc) [v]:
- Needs `host_can_do(9)`. `pack = 0x4ff2e0(pack_idx)` (index 0 = `host+0xf98` [hyp]); needs
  `0 <= slot < pack.size` and the item non-NULL.
- Fails if item byte `+0x32` or `+0x33` is set (locked/frozen [hyp]).
- Branches on the item class `item+0x08` (0x1d, 0x2f, 0x27 world-map travel, 0x3b token shop,
  0x2d skill item, ...). Equipment (`item+0x28/+0x2c` masks) goes through the equip C2S calls
  `0x8c90a0`/`0x8c9150`.
- Item `+0x0c` = tid (agrees with host-vitals-inventory.md).

`host_can_do` `0x50b650(ecx=host, int what)` (RET 4) [v]. Values whose meaning the call sites
show: 0 sit, 2 melee, 3 assist, 6 trade, 7 emote, 8 cast skill, 9 use item, 0xc pickup/gather
command, 0xd (command 10), 0xe (skill type 8), 0x12 select. Case 0 requires: not dead (bit 7
of +0x764), `host+0xe88 < 1`, `host+0xda0 == 0`, no work 0xd/5/0x10, and more.

`action_manager_has_work` `0x515910(ecx=host+0x13f8, int type)` [v]. It scans the active group
for `work+4 == type`, which is the same layout as `structs.action_manager`. Types seen:
- 0 stand (CECHPWorkStand)
- 2 trace (CECHPWorkTrace)
- 4: blocks casting and pickup
- 10 = **sit**: the factory `0x5148b0` builds CECHPWorkSit (vtable 0xdeb394) with `work+4 = 0xa`
  (`0x514de9`) [v]; normal attack stands up first while it runs
- 9 = the work built just before it (vtable 0xdeb208), not identified
- 0xb pick (CECHPWorkPick)

The sit work class CECHPWorkSit (vtable `0xdeb394`) is built by the work factory `0x5148b0`.

## 3. Host fields [v unless noted]

| Field | Offset | Evidence |
|---|---|---|
| own id (cid) | `+0x4b8` | compared with the target everywhere ("self"); `npc+0x2e4` is set to it |
| level | `+0x4c4` | CDlgCharacter `0x5c891d`; indexes the exp table `0x10e9358` |
| level2 (cultivation) | `+0x4c8` | string id `+0x3e9` |
| exp | `+0x4d4` | CDlgCharacter |
| sp | `+0x4d8` | CDlgCharacter |
| **unspent attribute points** | `+0x4dc` | `0x5c85f0` caps the pending adds at it; Txt_Point shows `+0x4dc - pending` |
| **vitality (VIT)** | `+0x508` | Txt_Vit = `+0x508 + dlg.pend_vit` |
| **energy (INT/MAG)** | `+0x50c` | Txt_Int |
| **strength (STR)** | `+0x510` | Txt_Str |
| **agility (DEX/AGI)** | `+0x514` | Txt_Agi |
| (max_hp / max_mp) | `+0x518 / +0x51c` | already confirmed |
| **selected target id** | `+0x59c` | GetSelectedTarget, SelectTarget, script slot 0x13c |
| money / money cap | `+0x5a0 / +0x5a4` | `0x50d350` (tid 0xbe4 = money) [hyp: names] |
| state word | `+0x764` | bit 7 dead (known), **bit 5 sitting** (§6), bits 2/3/4 unknown |
| info-ready mask | `+0x778 & 0xf == 0xf` | required by every shortcut command (`0x57bc10`) [hyp: meaning] |
| busy flags | `+0xb01` (melee/attacking [hyp]), `+0xb04 & 0xb` (blocks attack) | |
| positive skills | `+0x1420` APtrArray: **data `+0x1424`, count `+0x1428`**, cap `+0x142c` | `0x508550`, `0x511d80` |
| equip skills | data `+0x146c`, count `+0x1470` | `0x5086b0` |
| other skills | data `+0x1454`, count `+0x1458`; single `+0x1408` | `0x508dc0` |
| current cast skill | `+0x1404` (CECSkill*) | written before casting |
| combo object | `+0x1418` | `0x50df00` |

CECSkill (0x28 bytes, vtable `0xdf3bb4`; built in `0x511d80` / ctor `0x58e2d0`) [v]:

| Off | Field |
|---|---|
| +0x04 | `GNET::ElementSkill*` (vtbl +0x08 = type, +0x18 = cooldown time) |
| +0x08 | skill id |
| +0x0c | level |
| **+0x10** | **cooldown remaining** (ms [hyp]); 0 = ready |
| +0x14 | cooldown total (from ElementSkill vtbl+0x18) |
| +0x18 / +0x24 | bool flags (+0x18 must be 0 to cast) |

Evidence for +0x10/+0x14: `CECSCSkill::GetCoolTime` (`0x57b760`) returns `skill+0x10` and writes
`skill+0x14` into `*max`.

## 4. NPC / monster (CECNPC, monster vtable 0xdef3ac) [v]

| Field | Offset | Evidence |
|---|---|---|
| kind | `+0xb4` | 6 = monster (SearchTarget/CheckTargetMonster), 7 and 9 other NPC kinds |
| id / tid | `+0x118 / +0x11c` | known |
| **level** | `+0x124` | Win_HpOther `"[%d] %s"` (`0x6fdb59`); 150 is shown as "[?]" |
| **current HP** | `+0x12c` | `"%d/%d"` (`0x6fda6a`); S2C 0x21 writes it |
| **max HP** | `+0x178` | same; the dialog uses `max(1, value)` |
| radius | `+0x200` | skill range check |
| state flags | `+0x20c` | bit 7 = dead (attack handlers skip dead NPCs) [hyp: name] |
| name | `+0x258` (wchar*) | dialog/CheckTargetMonster (`+0x10c` override object) |
| owner/master id | `+0x254` | pets/summons; `host_attackable` |
| **target id ("whom it attacks")** | **`+0x1fc`** | S2C 0x21 handler `0x8266c0` writes `{+0x12c hp, +0x178 max_hp, +0x1fc target}` from `{id, hp, max_hp, target}`; CDlgHpOther passes it to target-of-target (`0x6fe370`) |
| last attack target | `+0x2e4` | written in the NPC attack-message virtual (`0x54f860`, `npc+0x2e4 = msg+4`) and when it attacks the host (`0x4ea810`) |
| MONSTER_ESSENCE* | `+0x394` | `+0x21c` role_in_war, `+0x2a0` attack speed, `+0x2b8` aggressive |

These replace the mob-data.md guesses (level +0x120, HP +0x128, max +0x168).

Detecting a mob that fights another player:
- `+0x1fc` is reliable for the selected target. S2C 0x21 (`npc_info_00`) is the per-target
  HP/target update; whether the server sends it for unselected mobs is [hyp].
- `+0x2e4` is updated for any visible mob that plays an attack. A rule: `+0x2e4 ∉ {0, host id}`
  while the mob is alive means it is busy with someone else [hyp].

## 5. Wrapper (CECPlayerWrapper) and its attacker set [v]

| Off | Field |
|---|---|
| +0x04 | host |
| +0x08 | `session = u32(game+0x20)`, copied by the constructor in `0x4fb600` (`0x4fc62f`) [v]; it is the `this` of `0x5cab40` and `0x6d2d00` |
| +0x14 | Lua callback object (vtbl+0xc(event, 0)) |
| +0x24 | force-attack byte (SetForceAttack) |
| +0x28 | failure counter (CastSkill/NormalAttack) |
| +0x30 | invalid-object map (SetInvalidObject) |
| +0x4c / +0x50 | `std::set<u32>` of NPC ids attacking the host (header / **size**) |
| +0x54 / +0x58 / +0x5c | pending queued cast: type (2 skill, 5 combo), id, arg |

- Insert: the policy event hook `0x84b5d0(attacker_id)` adds NPC ids (`id < 0` and not
  `0x40000000`) that are not the current `host+0x59c`. Called from the S2C "host attacked"
  handlers `0x4ea810` and `0x4eaac0` (they also take 25 endurance off the hit equipment) and
  from `0x54ffe0`.
- Remove: `0x8557d0`, called from the NPC manager `0x824490` and `0x826cf0`.
- SearchTarget also drops ids that are no longer in the NPC table.
- So `IsMonsterAttackMe` = "some NPC hit me and is still known". It does not depend on
  aggro range.

### Wrapper dependency (matters for the Payload)

The wrapper (vtable 0xe25288, 0x60 bytes) is created by host code `0x4fb600` when
`policy+0x24 == 0`.

Features that only work while `wrapper != NULL`:
- the attacker set (`0x84b5d0` fills it only if the wrapper exists);
- SearchTarget;
- the invalid-object map used by NpcCanAttack and MatterCanPickup;
- the force-attack byte.

The `host_*` natives do not need it. `0x501290` and `0x50ae70` read the wrapper only when
`policy+0x28` is not the empty-string sentinel `0x00f36034` (the Lua policy is running).

Wrapper-free way to detect mobs attacking the host:
- scan the NPC table for alive NPCs with `npc+0x2e4 == host+0x4b8` [hyp];
- for the selected NPC, also check `npc+0x1fc`.

SearchTarget (`0x854b40`) [v]:
1. Nearest live NPC from the attacker set (distance to `host+0x3c`).
2. Otherwise it walks the NPC list (`0x827d40(0, APtrArray<CECNPC*>)`) and the matter list
   (`0x823210`). It returns the first NPC with kind 6, `host_attackable(id, 0) == 1`, not
   invalid. Or the first matter allowed by the pickup mode and `host_can_take(tid)`.
Returns `(id, tid)` or `(0, 0)`.

## 6. Sitting [v]

- Is sitting: `(u32(host+0x764) >> 5) & 1`. `CECScriptCheckPlayerIsSitting` (vtable 0xe23358)
  → Check `0x83f080` → state slot 0x6c (`0x841d40`) reads exactly this bit. `host_can_do(1)`
  (move) also refuses while `+0x764 & 0xa0` (dead or sitting).
- Sit/stand toggle = `CECSCCommand::Execute` (`0x57bc10`) case 0 (command id at `sc+8 == 0`):
  - requires `host_can_do(0)`;
  - if sitting: `host_stand_up 0x4e2f80()` = C2S **0x2f** (2 bytes; `ecx` unused, plain `RET`);
  - else: C2S **0x2e** (2 bytes) = sit down. The server answer sets bit 5 and the CECHPWorkSit work.
- There is no native `CmdSitDown`. The Payload sends `{u16 0x2e}` / `{u16 0x2f}` through
  `send_game_data`.

## 7. Attribute points (character window) [v]

- CDlgCharacter (vtable 0xdf7708). The command map is built at `0x410f50`:
  - `confirm` → `0x5c8460`, `reset` → `0x5c8500`, `addauto` → no-op `0x489c00`
  - `Btn_Add*` mouse down/dblclk → `0x5c85b0` → `0x5c85f0`
  - `Btn_Minus*` → `0x5c86d0`
  - `Btn_Add*` button up → `0x5c87d0`
- Dialog name: "Win_Character" [hyp, string at 0xe18520].
- `0x5c85f0(btn)`: while `dlg+0x250 < host+0x4dc` it adds one point. By `btn->+0x18` name:
  `Btn_AddStr` → `dlg+0x25c`, `Btn_AddAgi` → `+0x260`, `Btn_AddVit` → `+0x254`, any other
  (the INT button) → `+0x258`. `+0x250` is the total.
- `confirm` (`0x5c8460`, **thiscall `(dlg, const char* cmd)`, RET 4**; the decompiler says fastcall, wrong: calling it without the arg crashed the Client) sends **C2S 0x16, 18 bytes**:
  `{u16 0x16, i32 vit, i32 energy(int), i32 str, i32 agi}`, then clears the pending counts.
- Direct use (no UI): build the 18-byte packet and call `send_game_data`. The client caps the
  sum at `host+0x4dc`; whether the server re-checks it is [hyp].

### send_game_data [v]

`0x8c1040(ecx = u32(game+0x20), void* buf, int len)` (RET 8). Callers allocate `buf` with
`0xbae2b0(ecx=0x1084604, len)` and free it with `0xbabe00(ecx=buf)` right after the call, so
the function copies the buffer and a stack buffer should do [hyp]. C2S ids seen with it:

| Id | Size | Meaning |
|---|---|---|
| 0x02 | 6 | select target |
| 0x04 | 6 | revive in town |
| 0x05 | 6 | revive by item |
| 0x08 | 2 | unselect |
| 0x16 | 18 | set status points |
| 0x2d | 10 | use skill item |
| 0x2e | 2 | sit |
| 0x2f | 2 | stand |
| 0x57 | 6 | accept revive |

`functions.send_packet 0x93c220` is not a separate path: it is one of the callers of
`0x8c1040`, so it wraps `send_game_data`.

`session = u32(game+0x20)` also keeps a per-command throttle map at `session+0x110`
(`0x4c8810`). `host_select_target` uses key 2 and `send_revive_in_town` key 4 [v].

## 8. DlgApi.GetObjProperty(dlg, obj, prop) [v]

The binding `0xb486d0` (registered as "GetObjProperty" in `0xb488d0`) calls
`0xb482d0(fastcall ecx=args, edx=results)`:
1. `m = get_aui_manager()`.
2. `d = m->vtbl[0x34](dlg)` (must be an AUILuaDialog).
3. `c = dialog_get_item(d, obj)`.
4. Checks `prop` against the property table (`0xb1b790`).
5. `bool c->vtbl[0x2c](const char* prop, void* out /*0x1008-byte PROPERTY_VALUE*/)`.
   The type code picks int / bool / float / string (types 9, 0xb..0x10 are strings) / color.

It is a generic UI read; prefer the memory fields above.

## 9. CheckTargetMonster (help script) [v]

`CECScriptCheckTargetMonster::Check` (`0x83e880`) uses the state object (vtable 0xe23928):
- slot 0x13c: target = `host+0x59c`
- slot 0x144: `(id & 0xc0000000) == 0x80000000` (NPC id)
- slot 0x14c: the NPC is in the NPC table (`0x4a3210`)
- slot 0x154: `npc+0xb4 == 6`
- then it compares the script parameter with the name `npc+0x258` (slot 0x15c), or with a
  string from `npc+0x24c` (slot 0x164) [hyp: monster type].

ID classes: NPC `0x80000000` set and `0x40000000` clear; matter `0xc0000000`; player id > 0.

## 10. Dropped matter: owner / "can pickup"

- Not found client-side. `host_pickup 0x50ae70` (RET 8) checks only:
  - host not dead and work 4 not running;
  - `(id & 0xc0000000) == 0xc0000000`;
  - the matter exists (`0x8231e0`);
  - mode == (`matter+0x150 == 2`);
  - for mode 1, `0x50b010(matter)`.
- `MatterCanPickup` checks only the pickup mode, `host_can_take(tid)` (pack has room via
  `0x55b2b0(tid,1,0)`, or money below cap) and the invalid map.
- So drop ownership is enforced by the server. On a refused pickup the bot should
  `SetInvalidObject`/blacklist the id, as the Lua policy does [hyp].

## 11. Corrections to earlier notes [v]

- **host-vitals-inventory.md**: `0x851150` is **ReviveByItem**, not AcceptRevive. It calls
  `0x6d2d00` (C2S 5) only if `host+0xb94 == 0`.
  - Real **AcceptRevive** = `0x850f20`. It sends C2S **0x57** `{u16 0x57, u32 0}` inline, with
    no precondition.
- `send_revive_in_town 0x5cab40` is **thiscall**, not cdecl:
  - `ecx = u32(wrapper+8)` = `session = u32(game+0x20)` [v], 1 stack arg (0), `RET 4`;
  - throttled by the timer map at `ecx+0x110`;
  - sends `{u16 4, u32 param}` via `send_game_data`.
- `0x6d2d00`: same `ecx`, `RET 4`.
- **mob-data.md** NPC level/HP offsets: see §4.

## Live checks needed

1. NPC `+0x124/+0x12c/+0x178` against Win_HpOther on a selected mob: the level should match
   MONSTER_ESSENCE `+0x220`, and max HP should equal life `+0x22c`.
2. NPC `+0x1fc`: select a mob another player is fighting and expect that player's id. Also
   check whether it updates for unselected mobs. Compare with `+0x2e4`.
3. Host STR/AGI/VIT/INT `+0x510/+0x514/+0x508/+0x50c` and points `+0x4dc` against the
   character window. Send C2S 0x16 with 1 point and watch `+0x4dc` drop.
4. Sitting: C2S 0x2e → bit 5 of `+0x764` set and work 10 running; 0x2f clears both.
5. Skills: enumerate `host+0x1424[0..+0x1428)` → (id `+8`, level `+0xc`). After a cast,
   `+0x10` > 0 and counts down to 0; `+0x14` is the full cooldown.
6. From the Payload: `host_apply_skill(host, id, 0, 0, -1)`,
   `host_normal_attack(host, 0, 0, 0, -1)`, `host_select_target(host, id)`,
   `host_use_item_in_pack(host, 0, slot, 1)` — return values and server reaction.
   (`force = -1` is a suggested default for direct calls; the CastSkill binding passes
   `wrapper+0x24 ? 1 : -1`.)
9. With `executor = "payload"` (no Lua policy), is `u32(0x0108b70c+0x24)` non-NULL in game?
7. `wrapper+0x50` goes above 0 when a mob hits the host and back to 0 after it dies.
8. Does `send_game_data` copy the buffer (is a stack buffer safe)?

## 9. Live checks (2026-12-17, level-8 Mercenary, island 1, Route stopped)

All calls ran on the UI thread through the Payload (`tcg payload --cmd ...`, debug only).
The natives return `bool` in `al`: the upper bytes of `eax` are garbage, so read the result as `bool`.

| Call | Result |
|---|---|
| `host_select_target(id)` | `host+0x59c = id`; the server then fills the mob's HP (`+0x12c/+0x178`, 297/297 = template). Refused while mob `+0x20c` bit 7 is set (it toggles every few seconds on idle mobs; `0x510900` checks it). |
| `host_normal_attack(0,0,0,-1)` | Walks in and attacks; mob `+0x1fc` becomes our id; lv7 mob died in ~20 s, +37 exp. The Client clears `host+0x59c` when the target dies. |
| `host_apply_skill(1111,0,0,-1)` | Ataque Contínuo: skill `+0x10` goes 3000 → 0 ms, ~1.3 s after the call (cast time). No MP cost. |
| `host_use_item(0, 3, 1)` | Poção Pequena de Cura: count 10 → 9, HP +~5/s over time. |

NPC manager walk: buckets `npc_man+0x20`, count `+0x2c` (769 live); node layout = `structs.hash_node`.
A dying mob's position reads NaN.

### Attribute points, live (2026-12-17)

- C2S 0x16 works: one `{0,0,0,1}` reached the server (AGI 16 → 17, points 25 → 24, still there after a relog).
- It was sent by calling `0x5c8460` as fastcall. That function is **thiscall `(dlg, const char* cmd)`, RET 4**, so the Client crashed on the return, after the send.
- **Do not use the CDlgCharacter pending fields.** On a dialog that was never opened, `+0x250..+0x260` held floats (vit 3199105753, agi 1053747912).
  - Calling the real thiscall confirm sent those values in one malformed 0x16. The server rejected it: nothing changed.
  - `0x5c85f0` (add) is capped by `+0x250 < host+0x4dc`, and a garbage total skips the add.
- The way we use now: the Payload builds 0x16 itself (`payload/src/packets.h`, tested) and sends it through `send_game_data 0x8c1040`.
  - Each value must be ≥ 0, the sum ≥ 1 and the sum ≤ a fresh read of `host+0x4dc`.
  - `0x8c1040` copies the buffer into a `GNET::Octets` (memcpy `0xd04110`), so a stack buffer is fine.
- Direct call live: `points 0 0 0 24` → AGI 17 → 41, points 24 → 0, Client fine.
- Sit / stand live: the Payload sends `{u16 0x2e}` / `{u16 0x2f}` through `send_game_data` after `host_can_do(0)`. Bit 5 of `host+0x764` turns on ~0.4 s later and off again after 0x2f.
- Sitting right after a kill did not take: the server answered nothing and the bit stayed 0. A retry a few seconds later worked. Retry the sit until the bit turns on.
- The regen rate while sitting was not measured: with AGI 41 the character took almost no damage from lv7 mobs.
