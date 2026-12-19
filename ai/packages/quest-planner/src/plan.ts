// The Quest Planner (ADR 0009; decisions in docs/design/phase-0.5-navigation.md): ranks the tasks
// the Daemon found eligible. The Daemon already dropped timed, party, boss and high-elite tasks.
import { extractJson } from "@tcg/shared";

export interface PlanReply {
  order: number[];
  why: string;
}

export function parsePlan(text: string, candidateIds: number[]): PlanReply {
  const j = extractJson(text);
  if (!Array.isArray(j.order)) throw new Error("no order array");
  const allowed = new Set(candidateIds);
  const order: number[] = [];
  for (const v of j.order) {
    const id = Number(v);
    if (Number.isInteger(id) && allowed.has(id) && !order.includes(id)) order.push(id);
  }
  return { order, why: typeof j.why === "string" ? j.why.slice(0, 300) : "" };
}

export const SYSTEM = `You plan quests (tasks) for a character in an online RPG that plays by itself. You get the
character, the tasks it can accept now (with exp/gold rewards, kind, level range, distances in metres to the giver
and deliverer, and the monsters to kill with level, HP, exp and rank), its active tasks, and how many times each
task was refused before (a refused task usually has an unmet prerequisite: an earlier task in its chain, a
time of day, a full bag).
Kinds: kill; talk; hand_over (an item the giver hands out); steps (several of these in a row, all checked as
doable; the monsters listed are those of its steps).
Rank them best first by TOTAL EXPERIENCE of the reward: the task that gives the most exp comes first, even
if it takes longer. Only between tasks with similar exp (within about 20 %) prefer the faster one.
Safety comes before exp: never a boss; elites only up to 2 levels above the character; leave out any task
whose monsters would likely kill the character (level or HP far above it); a task without exp only if its
reward is clearly useful (otherwise leave it out); push down tasks refused several times. You are asked
again after every finished task and every level up, so only the first pick matters now.
Reply ONLY with JSON: {"order": [task ids best first], "why": "one short sentence about the first pick"}.`;

export function userPrompt(req: Record<string, unknown>): string {
  return JSON.stringify({
    character: req.character,
    candidates: req.candidates,
    active: req.active,
    refusals: req.refusals,
  });
}
