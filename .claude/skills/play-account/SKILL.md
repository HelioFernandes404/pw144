---
name: play-account
description: Play or level a character of The Classic PW as the brain behind the bot - plan quests, start or resume an account, watch it, solve what gets stuck, and write down what was learned. Use when the user asks to level, resume, pause or check a character or account ("vamos upar o LP", "liga os WBs", "continua o helioep", "faz as missões", "o heliowb travou").
---

# Playing an account

Claude is the brain: it reads the game's data, picks the quests, starts the scripts, watches them and
fixes what fails. The scripts are the hands. Every problem solved ends in the project (a test, a rule,
a note), so the next session starts knowing it.

Answer the user in Portuguese, short, result first. Call characters by name, not by account number.

## 1. Load the context

1. Which account: `config/names.toml` maps spoken names ("LEP", "LWB God") to accounts.
2. Its state and how to start it: `docs/accounts/<name>.md`.
3. The user's rules: `tcg know rules`, `tcg know <class>` (`lp`, `wb`), and `tcg know <word>` for a
   quest, item or place before planning around it.
4. What is running: `tcg --account N status`. Another session may own an account: do not touch it.
   Account 2 is the miner and has its own rules (`tcg know mineração`).

## 2. Plan

- `scripts/quest-plan N` orders the quests by exp per minute over the whole route, choosing a Teleport stone or the way by itself
  for each leg, as the runner does. WBs: as it is. LP: `--cls 7`; it also prints each target's level, HP, way of fighting,
  whether it is quiet, and resistance to metal. Prefer quiet and weak to metal; `--quiet` leaves aggressive ones on the ground out (they killed helioep). `--without ID,ID` leaves quests out.
- A quest the plan does not know: `scripts/quest-catalog N` adds every one with a reward from a running Client (5 minutes).
- `tcg --account N quest suggest` and `quest why ID` answer for one quest.
- Leave out: quests of other classes, bosses, quests with a time window, monsters the character cannot
  reach. `quest why ID` gives the reason a quest is refused.
- Prefer quests that pay a weapon, armour or physical/magic ring the class uses: `quest rewards ID`.
- Put the ids in the queue file, one per line with the name as a comment. Tell the user the plan in a few lines.

## 3. Run

- Start it as `docs/accounts/<name>.md` says. Run it detached, so it outlives the session.
- Two characters together: only through `scripts/wb-restart` (`docs/wb-operations.md`).
- Watch with Monitor on `runs/account-N/quest-run.out` and with `scripts/stuck-watch N`.

## 4. When something goes wrong

1. Look before acting: the last lines of `quest-run.out`, the day's `events-*.jsonl`, `status`, `scripts/shot N`.
2. The runner takes orders while it plays: `tcg run why`, `skip`, `later`, `next ID`, `pause` (`docs/protocol/runner.md`). No restart for that.
   Get the character out first (another quest, a stone, another hunting ground), then find the cause.
3. If the cause is ours, fix the script and add the case to `scripts/test_quest_rules.py`. If it is the
   game's, write it to the Knowledge Tree.
4. Tell the user what happened, what it cost and what changed.

Which model reviews or does the reverse engineering: `HARNESS_ENGINEERING.md`.

## 5. Write down what was learned

Do it when it happens, not at the end.

| Learned | Goes to |
|---|---|
| A rule the user gave, a fact about a quest, item, place or class | `tcg know add ...` (`docs/knowledge.md`) |
| How the bot must behave | `scripts/quest-run` + a test in `scripts/test_quest_rules.py` |
| An address, packet or data layout | `re/symbols.toml` + `re/notes/` |
| Where the account stopped, how to resume it | `docs/accounts/<name>.md` |
| Which model does which work | `HARNESS_ENGINEERING.md` |
| How to play an account in general | this file |

Before ending a session, or when the user pauses an account, update `docs/accounts/<name>.md`: level,
last quest, next quests, what is pending with the user.

## Ask the user first

Spending gold beyond what `tcg know compras` allows, selling or discarding an item not yet authorised,
choosing skills or gear, touching an account another session owns, commit, merge and push.
Never print credentials or the Client's command line: it holds the password.
