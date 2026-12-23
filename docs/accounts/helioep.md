# helioep (account 4)

Class 7 (LP). Rules: `tcg know lp`, `tcg know compras`. Its logs and builds are in `/home/helio/pw144-b`.

## State, 2026-12-23 15:50
- Client, Daemon and keep-daemon of account 4 are closed (user asked). Accounts 1, 2, 3 were not touched.
- Level 51, cultivation 3 done. Cultivation 4: only 990 is left, accepted, at step 991.
  991: take item 3277 (in the task pack) to NPC 3272 at 337,904. 992: back to NPC 3288 at 470,568.
- Last position 329,974, open field. It died at 330,958 at 15:44, riding from Vila da Avalanche (325,973) to 337,904;
  the killer is unknown. Suggestion: fly that stretch.
- Gold 298,559. Seen in the bag: 84 potions 1801, and 1805 and 1809 (100 each before the boss fight, not recounted).

## Resume (only when the user asks)
    cd /home/helio/pw144-b
    setsid nohup scripts/keep-daemon 4 $PWD/build/keep/walk/tcgd $PWD/config/accounts/4.toml >> runs/account-4/keep-daemon.out 2>&1 < /dev/null &
    # once in the world:
    setsid nohup scripts/quest-run --account 4 --cls 7 --points --ride --stones --queue runs/account-4/quest-queue.txt >> runs/account-4/quest-run.out 2>&1 < /dev/null &
- The queue already ends in 990.
- Rules in `tcg know rules/compras`: gold needs the user's ok each time (skill lessons are released); the user picks the gear.

## Known limits
- Air combat (class 7): 10 flying dragons killed (1582). The boss mode is off (AIR_BOSS empty): the flight ended at the first
  cast, cause unknown.
- `+0xea` = "started by a death" (990) is inferred from one run; see re/notes/quests.md.
- The runner's fix for NPC 2305 (446,571, over water) did not get it onto the deck in its one run; landing on the deck from
  above with flyland.py did.
- Not in symbols.toml or the notes: flight item offsets, recipe list and flight list in elements.data.
- One-off scripts in `runs/account-4/`: peek4.py, flyland.py, boss.py, die.py (peek4 is imported by the others).
