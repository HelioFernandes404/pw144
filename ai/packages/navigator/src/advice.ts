// The Navigator advisor's closed menu (docs/design/phase-0.5-navigation.md). The Daemon validates
// again before acting; this only keeps malformed answers off the socket.
import { extractJson } from "@tcg/shared";

export const ACTIONS = [
  "walk_to",
  "swim_to",
  "jump",
  "recall",
  "mark_hazard",
  "fly",
  "wait",
  "change_goal",
  "give_up",
] as const;
export type Action = (typeof ACTIONS)[number];

export interface Advice {
  action: Action;
  x: number;
  z: number;
  r: number;
  ms: number;
  why: string;
}

const num = (v: unknown): number => (typeof v === "number" && Number.isFinite(v) ? v : Number.NaN);

export function parseAdvice(text: string): Advice {
  const j = extractJson(text);
  const action = (typeof j.action === "string" ? j.action : "") as Action;
  if (!ACTIONS.includes(action)) throw new Error(`unknown action ${action}`);
  const a: Advice = { action, x: 0, z: 0, r: 0, ms: 0, why: typeof j.why === "string" ? j.why.slice(0, 300) : "" };
  if (action === "walk_to" || action === "swim_to" || action === "mark_hazard") {
    a.x = num(j.x);
    a.z = num(j.z);
    if (Number.isNaN(a.x) || Number.isNaN(a.z)) throw new Error(`${action} needs x and z`);
  }
  if (action === "mark_hazard") {
    a.r = num(j.r);
    if (!(a.r > 0 && a.r <= 30)) throw new Error("mark_hazard needs r in (0, 30]");
  }
  if (action === "wait") a.ms = Math.min(Math.max(num(j.ms) || 5000, 1000), 60000);
  return a;
}

export const SYSTEM = `You are the last-resort navigator for a character in an online RPG that walks by itself.
Its own recovery (re-plan around the blocked spot, step aside, jump, walk back, Portal da Cidade = recall to town)
already failed. You get structured facts and a text map around the character (north up, cell_m metres per cell):
'.' walkable, '#' wall or steep, '~' water, 'H' known hazard, '@' the character, 'G' the goal, 'g' the map edge
toward a goal outside the map, '?' unknown. Row r, column c of the map is at
x = position.x + (c - 20) * cell_m, z = position.z - (r - 20) * cell_m.
Pick ONE action:
- walk_to {x, z}: a walkable point within 200 m that gets around the obstacle (never inside a hazard);
- swim_to {x, z}: a point across water; only aim at land at most 2 m above water_level, never a cliff;
- jump: a small ledge or rock is in the way;
- fly: take off and fly the rest of the trip at safe altitude (only when flight is allowed);
- recall: only if recall_ready is true and nothing nearby works;
- mark_hazard {x, z, r}: a spot that keeps trapping the character (r up to 30 m), the plan will avoid it;
- wait {ms}: something temporary (a crowd, a moving obstacle);
- change_goal: this goal cannot be reached from here;
- give_up: nothing sensible is left; a human will look.
Reply ONLY with JSON: {"action": "...", "x": 0, "z": 0, "r": 0, "ms": 0, "why": "one short sentence"}.`;

export function userPrompt(situation: Record<string, unknown>): string {
  const map = (situation.map ?? {}) as { rows?: string[]; cell_m?: number };
  const facts = { ...situation, map: undefined, cell_m: map.cell_m };
  return `Facts:\n${JSON.stringify(facts)}\n\nMap (north up):\n${(map.rows ?? []).join("\n")}`;
}
