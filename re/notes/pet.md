# Pet (mascote) of the Feiticeira: static map (build 2457)

Status tags: [c] confirmed in the client's own files; [s] seen in the static EXE or data, not live;
[h] hypothesis. What the code uses is in `re/symbols.toml` (`pet_corral`, `pet_data`, `host_summon_pet`, `host_recall_pet`).

## Items and monsters (elements.data, name's id sits 4 bytes before it)
- Jaula de Mascote = 12768 [c]. Storage: delivering it to the Gerente de Mascotes expands the
  pet bag. It is NOT a capture tool.
- Super Jaula de Mascote = 23367 [c]: expands the inventory to 10.
- Água da Fonte = 12842 [c]: "Água potável doada pelo Domesticador de Animais", +10 loyalty.
  11151 is a same-named quest ingredient (not the pet item).
- Escorpião Venenoso = monster tid 3306, level 2 [c].
- Ovo de Escorpião Venenoso = 10819 [h]: matches the monster field +0x228, one match only.
- Taming: the help text says the tamed monster becomes an egg item, hatched by the Gerente de
  Mascotes. So the pet comes from taming (skill 328), not from the cage.

## Skills (re/data/skills-pt.jsonl, skillstr)
- 328 Domesticar Animal (cls 3, lv 7, 150 MP, 25 s): tames a wild beast; +5% success per level;
  lower HP is easier. Needs the "Cultivo: Leal" tag [c].
- 329 Reviver Mascote (cls 3, lv 3, 0 MP): revives a dead pet for a % of current MP [c].
- 330 Curar Mascote (cls 3, lv 3, 5 MP, 2.8 s): heals the pet for fixed HP plus a % of magic attack [c].
- Violent attack: 687 猛击 "Ataque Violento" and 747 撕咬 "Mordida Violenta" (cls 127) [h]; icons
  宠物猛击, 宠物撕咬 in interfaces\skill_pet.xml. Per-pet skill lists not checked.
- configs\petautoskill.txt: 40 skill ids auto-cast on summon (e.g. 801-805, 2058-2146). 328-330 absent [c].

## State (pet panel, interfaces\petdetail0/1/2.xml)
- Fields: Fome (hunger), Lealdade (loyalty), Nível, Exp., Ração (food) [c labels; the layout is in the xml].
- Loyalty 0-999 tiers [c]: 0-50 indomável (0.6x attack, +10% XP speed); 51-150 temperamental
  (0.8x, +60%); 151-500 domável (1.0x, +100%); 501-999 leal (1.2x, +150%). Restore sets 0; death -20%.
- Food loyalty [c]: 11550 +120, 11551 +200, 11552 +250, 11553 +450, 11554 +10, 11580 +50, 11581 +100.
- Hunger: a hungry pet has growth problems [c]. Food = fresh water, grass, meat or fruit, with per-species favourites [c].

## Binary (ELEMENTCLIENT.EXE, static)
- Classes: CECPet (vtable 0xdefba4), CECPetData (0xdebc34), CECPetCorral (0xdebc2c), CECPetWords,
  CDlgHostPet (0xdffdac), CECSCPet (0xdf2a98), CECIvtrPetEgg (0xdf1fb8) [s, MSVC RTTI].
- AddPet: code near 0x52508e; calls CECPetData::Init at 0x5240d0; stores the new pet at corral+0x10 [h].
- Strings: "Btn_Summon%d" 0xe04214, "Game_PetBanish" 0xe041ec, "Voltou ao curral: outro mascote foi invocado." [s].
- NPC kind 7 (pet/summon) with owner +0x254 [s, combat-natives.md]. Host-to-corral pointer: NOT found.

## Open (needs live memory with a summoned pet)
- Host offset of the corral pointer; CECPetData offsets for Fome, Lealdade, Nível, Exp, Ração.
- Whether the scorpion's skills come from the monster record (its skill fields are not identified).
- Feeding and taming in game; which bag holds Água da Fonte.

## Live findings, account 3 (2026-12-19), scorpion summoned
- [live] host + 0x1410 = CECPetCorral (vtable 0xdebc2c). Slots: corral + 0x10 + 4*i, 21 slots
  (AddPet takes slot < 0x15). corral + 0x08 = active slot index, -1 none [decomp, see Riding].
- [live] corral slot 0 = CECPetData (vtable 0xdebc34), size 0x1ac. Its +0x14 is 10819 = Ovo de
  Escorpião Venenoso: the pet is the scorpion.
- [static] AddPet = FUN_00525030 (CECPetCorral::AddPet), called from FUN_004f3030 (the pet packet
  handler). FUN_005240d0 copies the packet into CECPetData at +0x04..+0x30.
- [live] Level 5, HP 186, attack 59, speed 6, loyalty 265 (272 later), magic defense 354 are NOT
  stored as u32, float or u16 in the object (0x1ac) nor in the sub-block at +0x190 (a UTF-16 path).
  They come from a sub-struct or are computed. Next: decompile the panel (CDlgHostPet, 0xdffdac).
- [live, 1 match] CECPetData +0x04 = loyalty (u32). Read 293 on 2026-12-19, the panel showed 293
  at the same time. Earlier reads (265, 272) came from the user's voice and may be stale.
- [static] Packet 0xee writes CECPetData +0x24; CECPetCorral +0x08 = active slot (0xe9 handler).

## Pet panel (CDlgHostPet vtable 0xdffdac, slot 6 = 0x64ff70) [static, objdump]
- Active pet P = [corral + 0x10 + 4*[corral + 0x08]].
- P+0x04 loyalty (cap 999; stages at 50/150/500) [live 292 -> 300].
- P+0x1c HP ratio float (bar = ratio*100) and P+0x38 HP [live 1.0 / 296]. NOT hunger, as guessed here before:
  packet 0xf7 (the pet died) zeroes both, 0x5248c0 computes max HP = +0x38 / +0x1c, and the summon 0x50ee00
  refuses a pet whose +0x1c is 0 [decomp].
- P+0x08 hunger state u32, 0 = fed (section "Hunger and water") [decomp + runtime].
- P+0x24 level ("%d" into the level control) [live 9; the user confirmed the pet leveled up from 5. Character is also level 9: re-check on a level where they differ].
- P+0x2c exp (bar = exp / table[level]). P+0x18 kind (1 = scorpion). P+0x0c species key (10492).
- HP, attack, magic defense, speed: computed from the species record (lookup 0x718e00 on
  G+0x224+0xd60, floats S+0x150..0x1dc) and the level; not stored in P.

## Hunger and water (2026-12-22)
- CECPetData +0x08 = hunger state. The panel 0x64ff70 names it with strings 3611..3616 of ingame.stf [decomp]:

  | +0x08 | name | loyalty gained per feed | loyalty lost every 5 min |
  |---|---|---|---|
  | 0 | Cheio | 100% | 0 |
  | 1 | Alto | 100% | 1 |
  | 2 | Desnutrido | 90% | 5 |
  | 3, 4 | Satisfeito | 80% | 15 |
  | 5..7 | Faminto | 60% | 50 |
  | 8 and up | Morrendo | 30% | 100 |

  The numbers are the tables 0xdbf200 (gain) and 0xdbf05c (loss), printed by string 3624 [asm + data file].
- Packet 0xf2 {u32 slot, u32 value} writes +0x08; packet 0xf1 {u32 slot, u32 value} writes the loyalty +0x04 [decomp 0x4f3030].
- [runtime, account 4, read-only recorder while the user fed it by hand] +0x08 went 0 -> 1 between 16:04 and 16:06
  with loyalty 8 -> 7; one Água Fresca (tid 8796, 99 -> 98 in the bag) at 16:08:14 and, in the same 0.4 s sample,
  +0x08 went 1 -> 0 and loyalty 7 -> 15. Nothing else in the 0x1ac bytes changed (+0xe4 is an animation timer,
  0..500 ms), nor corral +0x00..+0x77, nor host +0x528..+0x537. Values above 1: not seen live.
- Rule: +0x08 != 0 -> one Água Fresca, then wait for 0 before another.
- Pet food record (elements.data): +0x144 level, +0x148 loyalty (10 for 8796 and 12842), +0x150 food kind bit
  (16 = water). Species record: +0x1e4 mask of the kinds it eats; Cavalo Inicial 66212 = 29, water included [data file].

## Feeding: one path (2026-12-22)
- Feeding is using the item. CECIvtrPetFood (vtable 0xdf1f58) has its own cooldown getter 0x5776a0 (host +0xbd4 ms
  left, +0xbd8 total) and use check 0x5776d0: a pet is summoned and its species' food mask has the food's kind bit
  [decomp]. host_use_item 0x500280 asks both, then sends the ordinary use-item C2S 0x28 through 0x836b50 [decomp].
- The 13 callers of 0x500280 are the bag, the quick bars, the item shortcut and Lua; 0x836b50 has 3 callers, all in
  the host (flight, 0x4e38ad, 0x500280) [asm]. No other feed packet: the pet C2S are 0x64 summon {u32 slot},
  0x65 recall, 0x66 set free {u32 slot} and 0x67 pet command [asm]. So whichever way the user fed it, `useitem` is it;
  what the 0x67 commands carry was not read further [inferred for the panel].
- With no pet summoned the use is refused: a hungry mount can only be watered while it is out [decomp].

## Hatching (2026-12-23; nothing sent live yet)
- An NPC hatches eggs when bit 0x200 of NPC_ESSENCE +0x350 is set (0x400 = the reverse, pet back to egg): the NPC
  dialog adds its option only then [asm 0x682ce8, 0x682d99] and the option opens Win_PetHatch [asm 0x68829d]. Ten
  NPCs: Gerente de Mascotes 9762 and the Domesticadoras 11534, 11561..11568 [data file].
- Confirm of the hatch dialog 0x69fda0 [decomp]: item kind 0x1a (vtable 0xdf1fb8); class bit in egg +0x70; host level (or
  host +0x1678 if higher) >= max(egg +0x6c, i16 egg +0x88); money host +0x5a0 >= record +0x148; a free slot among the first
  corral +0x0c. Then C2S 0x25, service 0x1c, `{u32 pack slot, u32 egg tid}`. Messages: 0x8f class, 0x83 level, 0x47
  money, 0x92 corral full. The reverse (0x6a29f0) is service 0x1d.
- Like the other services it is sent after the hello 0x23 [inferred: the dialog only opens from an NPC's].
- Cavalo Inicial 59027 [runtime, both Bárbaros, read-only]: level 20, every class (0x3ffff), pet level 1, cost 0;
  corral capacity 1, empty. So it is free, and a second pet needs a bigger corral.
- Seen as done: AddPet fills a corral slot (section "Live findings") [decomp]; the egg should leave the bag [inferred].
- Records of elements.data: eggs count at 0x2b8abfc, 19 x 0x75c, name +4, species +0x144, hatch cost +0x148, cost of the
  reverse +0x14c; pet food right after, count at 0x2b937d4, 16 x 0x168, name +4 [data file: the lists join].

## Riding (2026-12-22)
- Host +0x68c = tid of the ridden pet, 0 on foot (+0x690 its colour) [decomp].
- Summon 0x50ee00(slot): host_can_do(0x11), HP ratio not 0, 0x501c90 (stops the walk; refuses in a jump, a slide or
  while falling), pet level limit; then C2S 0x64. The ride action 0x4d0c80 also refuses while flying (host state bit 4) [decomp].
- Recall 0x50f080: 0x501c90, then C2S 0x65 [decomp]. S2C 0xe9 = summoned (writes corral +0x08), 0xea = back in
  the corral (writes -1), 0xeb = summon or recall in progress (+8 = 50 ms units), 0xec = over [decomp 0x4f3030].
- host_can_do refuses while riding: 0 sit, 2 melee, 4 flight, 7 emote, 8 skill, 0x14. Not refused: 5 pick up,
  9 use item, 0xb [decomp 0x50b650]. No check found for talking to an NPC; the server's answer to it is unknown.
- 0x50b650 cases do not name water; whether the server lets one mount or stay mounted while swimming is unknown.
- Bárbaro: the summon check host_can_do(0x11) does not look at the shape (host +0x64c & 0xc0), while flight, sitting and
  emotes refuse 0x80 [decomp 0x50b650]; that 0x80 is the tiger form is [inferred]. Whether the server lets a tiger mount
  is unknown.
- Level: the summon compares pet level with the host's only when host +0x92e is not 0 [decomp]; it is 0 on both Bárbaros
  [runtime]. So the level that counts is the egg's.
- Speed: Cavalo Inicial record +0x180 = 8.0 m/s, +0x184 = 0.1 per level [data file; field names inferred];
  host +0x52c read 8.0 [runtime], +0x534 flight 5.2 [runtime]. The run speed on foot was not read.
