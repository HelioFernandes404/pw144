# How monsters chase (build 2457, runtime)

Recorded on account 2, 2026-12-23, 14:12 to 14:46: every monster in view twice a second, 7 chases, levels 70 to 93.

- `npc.target` holds the character's id 0 to 4 s before the first HP loss, or shows up together with it.
- It stays set for 9 to 25 s, also while the character flies away.
- The monster stands within 10 m of its home when it begins, follows as far as 10 to 34 m from it, and is
  back within about 10 m of it 15 to 25 s after it began.
- 5 of the 7 began at a Mine: the monster was 7, 11, 12, 15 and 19 m from the character and 0 to 5 m from its own
  home, so it lived beside the Mine and was not lured.

Inferred, not verified live: sight range in elements.data (MONSTER_ESSENCE `+0x260`, 11 to 13 m for the
monsters of this area, 16 m for the largest).

Used by `core/features/guards.h`: reach 16 m, a home is learned again 30 s after an attack.
