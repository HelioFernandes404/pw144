# helioep (account 4)

Class 7 (LP). Rules: `tcg know lp`, `tcg know compras`. Its logs and builds are in `/home/helio/pw144-b`.

## State, 2026-12-23 21:41
- Playing, from front B (`b/up-lp`). Level 55, 76,642 exp at 21:41; part 1 of the Pilar is done (20604), part 2 begun. Cultivation 4 quests handed in.
- Daemon of build/keep/pvp. Out of the queue, aggressive foes killed it: 1491 (8 of 20 done), 22426 (5 of 10 done), 22429 (flying foes of level 51, 2 of 10 done); so 1493 and 2220 are out too. Queue: the line of the Pilar Esquisito, which the user prefers (`tcg know pilar`), part 1; then its part 2, 1341:1 and 1342.
- The user chose (21:12) the magic attack stone for 1341 (choice 1, Pedra das Nuvens) and released no more gold for potions: 650 left of the 20,000.
- 1518, 1519 and 22409 are left out until there are strong potions: they killed it.

## Resume (only when the user asks)
    cd /home/helio/pw144-b
    setsid nohup scripts/keep-daemon 4 $PWD/build/keep/pvp/tcgd $PWD/config/accounts/4.toml >> runs/account-4/keep-daemon.out 2>&1 < /dev/null &
    # once in the world:
    setsid nohup scripts/quest-run --account 4 --cls 7 --points --ride --stones --queue runs/account-4/quest-queue.txt >> runs/account-4/quest-run.out 2>&1 < /dev/null &
- Rules in `tcg know rules/compras`: gold needs the user's ok each time (skill lessons are released); the user picks the gear.

## Known limits
- Air combat (class 7): 10 flying dragons killed (1582). The boss mode is off (AIR_BOSS empty): the flight ended at the first
  cast, cause unknown.
- `+0xea` = "started by a death" (990) is inferred from one run; see re/notes/quests.md.
- The runner's fix for NPC 2305 (446,571, over water) did not get it onto the deck in its one run; landing on the deck from
  above with flyland.py did.
- Not in symbols.toml or the notes: flight item offsets, recipe list and flight list in elements.data.
- One-off scripts in `runs/account-4/`: peek4.py, flyland.py, boss.py, die.py (peek4 is imported by the others).
