import { describe, expect, it } from "vitest";
import { pickWindow, type HyprClient } from "./capture.ts";

const win = (pid: number, w: number): HyprClient => ({
  address: `0x${pid}`,
  pid,
  class: "elementclient.exe",
  at: [0, 0],
  size: [w, w],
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
});
