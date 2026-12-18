# Loot: monster drops and items on the ground (build 2457)

## Drop table (elements.data MONSTER_ESSENCE, record stride 0x680) [v offline]

| Off | Field |
|---|---|
| 0x4cc | f32[4] chance of dropping 0, 1, 2, 3 items (Sereia Fantasma: 0.80 / 0.15 / 0.04 / 0.01) |
| 0x4e4 | 32 × `{u32 item id, f32 probability}` |

Sereia Fantasma (25092) drops, among other items:
- Poção Média de Cura (8618), probability 0.116;
- Poção Média do Espírito (8648), probability 0.077.

## Potion ids (elements.data `{major, sub}` types)

| Kind | Type | Ids |
|---|---|---|
| HP (Cura) | 1794/1795 | 1796–1801, 8617–8621 |
| MP (Espírito) | 1802/1803 | 1804–1809, 8647–8651 |
| Hybrid (Recuperação) | 1794/6514 | 8612–8616 |

The Auto Leveling loot list (`LevelingConfig::lootTids`) is all of these.

## Items on the ground [v live]

- Dropped items are matter objects (kind 8), the same table as the Mines.
- `matter+0x150 == 1` marks an item on the ground; Mines have 2. Flag 3 was seen on tid 3044.
- `matter+0x114` holds the item id (tid), not a Mine template.
- `host_pickup(id, 0)` makes the character walk to the item and pick it up. Live: walked 48 m; Poção Média do Espírito ×1 landed in slot 25.
- The client has no drop-owner field. The server refuses other players' drops, so Auto Leveling gives an item up after 20 s and ignores it from then on.
