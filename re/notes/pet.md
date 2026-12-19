# Pet (mascote) of the Feiticeira: static map (build 2457)

Status tags: [c] confirmed in the client's own files; [s] seen in the static EXE or data, not live;
[h] hypothesis. Nothing here is in `re/symbols.toml` yet: no live read has confirmed a field.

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
  (AddPet takes slot < 0x15). corral + 0x08 = active slot index [h].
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
- P+0x1c hunger ratio float (bar = ratio*100) and P+0x38 int [live 1.0 / 296; HP ratio not ruled out].
- P+0x24 level ("%d" into the level control) [live 9; the user confirmed the pet leveled up from 5. Character is also level 9: re-check on a level where they differ].
- P+0x2c exp (bar = exp / table[level]). P+0x18 kind (1 = scorpion). P+0x0c species key (10492).
- HP, attack, magic defense, speed: computed from the species record (lookup 0x718e00 on
  G+0x224+0xd60, floats S+0x150..0x1dc) and the level; not stored in P.
