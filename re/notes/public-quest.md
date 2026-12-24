# Public quests (build 2457): Trincheira Apodrecida, Task 20759

Sources: **data** = tasks.data / elements.data, **asm** / **decomp** = static, **runtime** = account 2, 2026-12-23.
Chapters 2 (20777, NPC 25905) and 3 (20801, NPC 25907) have the same shape, level 95-150 [data].

## The quest

- Giver 25904 "Guarda Zhen Sheng Feng", map (546.8, 97.9), beside waypoint 7801; level 60-90; may be taken again at once [data].
  Normal hello + accept; one public quest at a time (error 0x21, `0x9236e0`) [asm]. Accepted mid-cycle too [runtime].
- Left for Cidade das Feras after the reward: the screen showed "Missão Falhou" (22:16) [screen].
- Fails outside x 1032..2041.8, z -4599.7..-3593.3 of world 1; a death does not fail it [data]. A relog keeps it [runtime].
- Opening hours 9:00-22:00 according to the game's FAQ text [data]. A cycle in its elite stage was still open at 22:02 [runtime];
  it went on to the bosses and the reward at 22:15 [user, screen].
- Contribution of a kill is shared by damage; 25868 gave 80 alone (30 shared + 50 personal) and 2 to 18 when another player
  took part, 25869, 25871 and 25872 gave 30 [runtime].

| Stage | Counter | What | Contribution per kill [data] |
|---|---|---|---|
| 20760 | 100202 > 199 | 200 of 25868..25872 | 30 |
| 20761 | 100205 == 0 | pause, some seconds | |
| 20762 | 100203 > 49 | 50 of 25873, 25874 (467,737 HP) | 300 |
| 20763 | 100205 == 0 | pause | |
| 20764 | 100204 > 1 | 25875 twice (4,338,682 HP) | 3000 |
| 20765 | 100205 == 0 | pause | |
| 20766 | 100206 == 1 | ranking and reward, ~40 s | |
| 20767 | 100207 == 1 | ~2 min, then the root leaves the list | |

Monster names in the quest text differ from the monsters' own: go by id. They stand at map (518..537, 107..137).
A cycle lasts 6 to 9 min with 40 to 75 people [runtime].

- Reward: item 42874 "Quest Pública I", by rank **within the class**: 1st 10, 2-3 8, 4-6 7, 7-10 6, 11-13 4, 14-16 3, 17-20 2
  [data]. A minimum contribution of 200 (`award +0x90`) is `hypothesis`.
  The user got 8 on 2026-12-23 at 22:15, with others of the class in the cycle [user]; the bag was not read.

## Template [data + decomp; runtime where the reader uses it]

`+0x121` public quest root, `+0x12e` stage; `+0x130` / `+0x134` count / array of 0x10-byte entries `{u32 monster, i32 whole, u32, i32
personal}`: what gives contribution. `+0x3aa` compare on, `+0x3ab` 0 = or / 1 = and, expressions at `+0x3af`, `+0x3c3`.

## State in memory [asm + runtime]

- `0x10b43a0` i32[6]: root, stage, stage before, my contribution, my rank in the class, overall rank (S2C 0x11c, `0x6a8e60`).
- Counters: map at `u32(u32(0x10a7bcc) + 0x1c) + 0x134`; buckets `+0xc`, bucket count `+0x18`; node `{next, i32 value, i32 key}`,
  bucket `key % count`. Sent to everyone near, in the quest or not.
- Ranking (S2C 0x11d): arrays at `0x10b42d0 + 0x10 * class`, 12 = all, `{begin, end, capacity, count}`; not read by the code.
- `0x10a8370` i32: "Total dos jogadores participantes" of the ranking window: the second u32 of S2C 0x11d (`0x4c53a0`, shown by
  `0x6a80a0`) [decomp]; live 2, with 2 players in the ranking [runtime]. Whether it still updates out of the area is not known.
- The ranking window shows a reward only from `award +0x90` contribution up (`0x6a80a0`) [decomp]: 200 here [data].
- Alone, a Bárbaro of level 73 does about 1,300 damage a second to an elite, which hits for up to 280: 6 min each [runtime].

## The active list runs ahead of the server [runtime]

Kills of the elites and bosses count before their stage. When stage 1 ends the Client sees 100203 > 49 at once and closes stages 2
to 5 in its own list within 1 s, while the server resets the counter and is in 20762 for another two minutes. The stage to work on is
the one at `0x10b43a4`.

## Played cycles, 2026-12-23 [runtime, account 2]

- **A dialog left open holds the character.** `npchello` + `taskaccept` without closing `Win_NPC`: in the air over the
  NPC, `flyto`, `hold 8`, `moveto`, `stop` and `land` moved nothing for over a minute. `command Win_NPC IDCANCEL`
  freed it at once. `NpcService::close` does this for the Daemon's own visits.
- **No reward under 200 points**: 103 points (9th of the class) and 118 points (7th) brought no Quest Pública I.
- The relog keeps the Task and the points and loses the buffs.
- Both bosses dead (20765, 20766): the way back to the NPC can start, about 40 s before the pause (20767, 2 min).
- Low way from the NPC to the deep spawns, clear in the obstacle map: map (544.3, 99.6) at y 224, (541.4, 106.8) at
  y 256, (522.5, 128.5) at y 256. 53 s; straight up to y 285 first took 55 s.
