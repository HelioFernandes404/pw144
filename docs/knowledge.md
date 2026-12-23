# Knowledge Tree

`knowledge/<branch>/<file>.toml` holds what the game's own data does not say: the user's rules, what
play showed, and results that took long to work out. Read it with `tcg know`; edit it by hand or with
`tcg know add`. It is offline: no Daemon, no Client.

Branches: `classes`, `quests`, `items`, `places`, `market`, `rules`, `general`.

## Entry

One table per entry; its id is `<branch>/<file>/<entry>`, in `a-z`, `0-9` and `-`.

```toml
[pedra-de-teleporte]
names = ["Pedra de Teleporte"]
tids = [33916]
text = "Leva direto a qualquer ponto já liberado. Gasta 1 pedra."
source = "live"
date = 2026-12-23
ref = "re/notes/quest-awards.md"
```

| Key | Meaning |
|---|---|
| `names` | words to find it by, in Portuguese or as the game writes them |
| `tids` | items, NPCs, monsters or skills |
| `quests` | Task ids |
| `classes` | class ids, 0 to 9 (4 WB, 7 LP) |
| `at` | `[[x, z], ...]`, map coordinates as the game shows them, not world ones |
| `text` | required; Portuguese, one fact, at most 700 bytes |
| `source` | required: `user` (they said it), `live` (seen in the game), `game-data` (read from its files), `inferred` (nobody saw it) |
| `date` | required, unquoted: when it was said, seen or read |
| `ref` | a file of the repository, `#section` optional |

At least one of `names`, `tids`, `quests`, `classes`, `at` is required. Unknown keys, wrong types and
other values are errors, and one bad file fails every command; `core/tests/test_knowledge.cpp` checks
the repository's tree and its links.

## Commands

```bash
tcg know                              # the tree
tcg know wb pontos                    # every word must match; accents, case and plural do not matter
tcg know missao 922 --json            # numbers match whole; exit code 1 when nothing is found
tcg know add places/npcs/fulano --text "Vende arco." --source live --names "Fulano,arco" --at "253,645"
```

`add` takes `--names`, `--tids`, `--quests`, `--classes` (commas), `--at "x,z;x,z"`, `--date` (today when
left out) and `--ref`. It never changes an entry that exists.

## What goes in

- One source per entry. A fact the user gave and a guess about it are two entries.
- Prices and anything else that changes say so through `date`; search again before acting on them.
- Not what a command already answers: `quest why`, `quest rewards`, `npc`, `teleport list`, `skill list`.
- Addresses, packets and offsets go to `re/`. Never credentials or personal data.
