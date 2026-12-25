# heliowb (account 1) and heliowbgod (account 3)

Class 4 (WB), always played together. Rules: `tcg know wb`, `tcg know dupla`. Restarts and watching:
[wb-operations.md](../wb-operations.md).

## State, 2026-12-23 18:42

- Both level 29 (43,079 and 42,139 exp; level 30 needs 58,000), at 571,677 in Cidade do Dragão, games closed.
- STR 92, AGI 20, VIT 50, no points left. Marreta Dupla do Guarda, Anel Único, Símbolo Militar.
- Last quest done: 888 Diamantes. Queue `runs/shared/wb-queue-rate.txt`, what is left: 1870 and 7656 (both
  from level 30), 902, 903, 904, 906, 907, 23188, 2837.
- By exp per minute they made 173,935 exp in one hour (23 to 27); quests picked by hand made 156,039 (15 to 22).

## Start

In `/home/helio/pw144-b`, where their logs, queue and builds are (`build/keep/nav`, outside git):

    systemd-run --user --collect --quiet --working-directory="$PWD" bash -c 'exec scripts/wb-restart > runs/shared/wb-restart.out 2>&1'

`runs/shared/queue-name` names the queue file; `runs/shared/pause-after.txt` with a quest id pauses both after it.

## Next

- At level 30 the runner turns PvP mode on, for the server's exp bonus: confirm it and measure the bonus (`re/notes/pvp.md`).
- Ring quests from level 30: 6518, 6520, 1342, 1651. Wings are possible from level 30.
- Killed by players with PvP on: only record it, no warning and no reaction (user, 2026-12-23; `tcg know pvp`).
