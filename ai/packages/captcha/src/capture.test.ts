import { describe, expect, it } from "vitest";
import { findCover, pickWindow, type HyprClient } from "./capture.ts";

const win = (pid: number, w: number): HyprClient => ({
  address: `0x${pid}`,
  pid,
  class: "elementclient.exe",
  mapped: true,
  hidden: false,
  visible: true,
  at: [0, 0],
  size: [w, w],
  workspace: { id: 1, name: "1" },
});

describe("pickWindow", () => {
  it("takes the window of the Account's Client, not the largest", () => {
    expect(pickWindow([win(1, 900), win(2, 700)], 2).pid).toBe(2);
  });
  it("fails when that Client has no window", () => {
    expect(() => pickWindow([win(1, 900)], 2)).toThrow(/pid 2/);
  });
  it("without a pid, refuses to guess between several Clients", () => {
    expect(() => pickWindow([win(1, 900), win(2, 700)])).toThrow(/refusing/);
    expect(pickWindow([win(1, 900)]).pid).toBe(1);
  });
  it("keeps a Client on another workspace (it is activated before capture)", () => {
    const other = { ...win(2, 700), visible: false, workspace: { id: 1, name: "1" } };
    expect(pickWindow([win(1, 900), other], 2).pid).toBe(2);
  });
});

describe("findCover", () => {
  it("finds a floating window over the Client on the same workspace", () => {
    const game = win(2, 700);
    const floating = { ...win(3, 300), class: "foot", floating: true, at: [400, 100] as [number, number] };
    expect(findCover(game, [game, floating])?.class).toBe("foot");
  });
  it("ignores floating windows elsewhere or without overlap", () => {
    const game = win(2, 700);
    const aside = { ...win(3, 300), floating: true, at: [900, 0] as [number, number] };
    const otherWs = {
      ...win(4, 300),
      floating: true,
      at: [100, 100] as [number, number],
      workspace: { id: 2, name: "2" },
    };
    expect(findCover(game, [game, aside, otherWs])).toBeUndefined();
  });
});
