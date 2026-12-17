# Pickup arity patch

`PlayerAPI.Pickup(id)` calls the native pickup with mode 0 (ground item). Resource Mines need
mode 1. The patch rewrites the push of the constant 0 into "push (lua arg count - 1)", using the
space of a redundant store, so `Pickup(id)` keeps mode 0 and `Pickup(id, 1)` uses mode 1.

before: `8b7de8 8b4e04 6a00 57 897de8 e8d3abcbff`
after:  `8b7de8 8b4e04 8b45d8 48 50 57 e8d3abcbff`

The pattern must occur exactly once in the executable.
