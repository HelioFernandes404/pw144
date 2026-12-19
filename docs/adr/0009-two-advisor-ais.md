# Two advisor AIs: Quest Planner and Navigator

The Auto Quest ranking and the last-resort movement recovery are delegated to two separate AI
processes in `ai/` (Agent SDK, like the Challenge solver), each with its own Daemon socket role:

- **Quest Planner** (`ai/packages/quest-planner`): receives the available tasks with their facts
  (reward exp/items, kind, monsters, boss/elite, walking estimate) and returns a ranked plan.
- **Navigator advisor** (`ai/packages/navigator`): receives a stuck situation (local map grid,
  heights, hazards, attempts, client signals) and returns one action from a closed menu.

They stay separate so the Navigator can serve any feature that moves (leveling, gathering,
quests). Both are advisors: the Daemon validates every answer, executes it, and keeps working
without them (nearest-reachable rule for quests, stop and notify for movement).

## Consequences

- `ai/` still never reads memory: the Daemon sends structured facts, never screenshots.
- Every call and its token cost is logged (`ai.request` / `ai.answer` events, `tcg stats`).
- What the Navigator learns (hazards, crossings) is stored per map and shared across Accounts.
