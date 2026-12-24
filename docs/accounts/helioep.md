# helioep (account 4)

Class 7 (LP). Rules: `tcg know lp`, `tcg know compras`. Its logs and builds are in `/home/helio/pw144-b`.

## State, 2026-12-23 22:43
- **Paused by the user**, out of the game at 97,635 (beside the NPC of 1519). Level 57, 241,951 exp, 146,504 to level 58. Front B (`b/up-lp`).
- Next: 1519, begun, 5 of 10 left (1077, quiet, level 49). The user said yes (22:40); told them it stops at the first death. Nothing safe is left after it.
- Pilar Esquisito: part 1 done; of part 2 done 20610, 20605, 20606 (3 of the 7 Símbolos da Glória Abissal 25722, keep them). 20625 (600,000 exp) is accepted, but the Daemon refuses its monster (elite, level 60): the user decides.
- Out of the queue, aggressive foes killed it: 1491 (8 of 20 done), 22426 (5 of 10 done), 22429 (2 of 10 done).
- Bag: 2 free slots. "Itens fracos" may go (user, 22:40): `--sell-old` sells 12602 and the spare ring 12600, nothing sold yet. The cape 2096 is kept: the cape slot is empty, the user has not been asked.
- Pedra das Nuvens (3641) is in the bag; the user asked what it is and has not said to set it.
- The user chose (21:12) the magic attack stone for 1341 (choice 1, Pedra das Nuvens) and released no more gold for potions: 650 left of the 20,000.
- 1518 and 22409 are left out until there are strong potions: they killed it.

## Resume (only when the user asks)
    cd /home/helio/pw144-b
    setsid nohup scripts/keep-daemon 4 $PWD/build/keep/pvp/tcgd $PWD/config/accounts/4.toml >> runs/account-4/keep-daemon.out 2>&1 < /dev/null &
    # once in the world:
    setsid nohup scripts/quest-run --account 4 --cls 7 --points --ride --stones --sell-old --queue runs/account-4/quest-queue.txt >> runs/account-4/quest-run.out 2>&1 < /dev/null &
- Rules in `tcg know rules/compras`: gold needs the user's ok each time (skill lessons are released); the user picks the gear.

## Known limits
- Air combat (class 7): 10 flying dragons killed (1582). The boss mode is off (AIR_BOSS empty): the flight ended at the first
  cast, cause unknown.
- `+0xea` = "started by a death" (990) is inferred from one run; see re/notes/quests.md.
- The runner's fix for NPC 2305 (446,571, over water) did not get it onto the deck in its one run; landing on the deck from
  above with flyland.py did.
- Not in symbols.toml or the notes: flight item offsets, recipe list and flight list in elements.data.
- One-off scripts in `runs/account-4/`: peek4.py, flyland.py, boss.py, die.py (peek4 is imported by the others).
