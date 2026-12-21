import { describe, expect, it } from "vitest";
import { parseAdvice, userPrompt } from "./advice.ts";

describe("parseAdvice", () => {
  it("reads a walk", () => {
    expect(parseAdvice('Sure. {"action":"walk_to","x":10.5,"z":-3,"why":"around the rock"}')).toMatchObject({
      action: "walk_to",
      x: 10.5,
      z: -3,
    });
  });
  it("rejects actions outside the menu", () => {
    expect(() => parseAdvice('{"action":"teleport"}')).toThrow();
    expect(parseAdvice('{"action":"fly"}').action).toBe("fly");
  });
  it("needs coordinates and a sane hazard radius", () => {
    expect(() => parseAdvice('{"action":"walk_to"}')).toThrow();
    expect(() => parseAdvice('{"action":"mark_hazard","x":1,"z":2,"r":80}')).toThrow();
  });
  it("clamps waits", () => {
    expect(parseAdvice('{"action":"wait","ms":999999}').ms).toBe(60000);
  });
});

describe("userPrompt", () => {
  it("puts the map rows after the facts", () => {
    const p = userPrompt({ purpose: "quest", map: { cell_m: 4, rows: ["..@..", "~~~~~"] } });
    expect(p).toContain('"purpose":"quest"');
    expect(p).toContain('"cell_m":4');
    expect(p.endsWith("..@..\n~~~~~")).toBe(true);
  });
});
