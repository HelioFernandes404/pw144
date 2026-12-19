import { describe, expect, it } from "vitest";
import { parsePlan, userPrompt } from "./plan.ts";

describe("parsePlan", () => {
  it("keeps only candidate ids, once each, in order", () => {
    const r = parsePlan('Plan: {"order":[20093, 99999, "20126", 20093], "why":"close and quick"}', [20126, 20093]);
    expect(r.order).toEqual([20093, 20126]);
    expect(r.why).toBe("close and quick");
  });
  it("rejects replies without an order", () => {
    expect(() => parsePlan('{"best": 1}', [1])).toThrow();
  });
});

describe("userPrompt", () => {
  it("sends the facts the Daemon gave", () => {
    const p = JSON.parse(
      userPrompt({
        type: "quest.plan_request",
        id: 3,
        character: { level: 17 },
        candidates: [],
        active: [],
        refusals: {},
      }),
    ) as { character: { level: number }; type?: string };
    expect(p.character.level).toBe(17);
    expect(p.type).toBeUndefined();
  });
});
