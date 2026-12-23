# Work fronts

How two lines of work run at the same time without colliding. The letter is the place, the topic goes in
the branch name. Command: `scripts/front` (`--help`).

| Folder | Role | Branch |
|---|---|---|
| `pw144` | `master` only; nobody develops here | `master` |
| `pw144-a` | front A, the first one opened | `a/<topic>` |
| `pw144-b` | front B, only when there is a second | `b/<topic>` |

```bash
scripts/front list                                  # topic, account, what is not committed or merged
scripts/front open mineracao-rotas --account 2      # first free letter: folder, branch, build
scripts/front sync                                  # master into this front
scripts/front close                                 # full check, merge into master, push, letter free
```

## Rules

1. One front, one responsible session. Another session does not edit or commit in its folder; subagents
   of the owner may.
2. A game account belongs to one front. `open` refuses an account another front has.
3. When the user asks for a new line of work ("abre uma frente para X"), run `front list`, then `front open`.
   Do not create worktrees by hand. A small fix for the topic of an open front goes in that front.
4. Commit small and often, once the user has said the front may commit. Run `front sync` at least once a
   day and before starting something big.
5. `front close` merges and pushes: only when the user asks.
6. A third front needs the user's ok: this computer has little memory.
7. After `close` the folder stays, with its build and `runs/`, for the next topic of that letter.

The list of open fronts is `.git/fronts.json`, shared by all the folders and outside git.

Why: on 2026-12-22 and 23 front A had no folder of its own and spread over three, several sessions shared
front B, and it merged after a day and a half with over 200 uncommitted files.
