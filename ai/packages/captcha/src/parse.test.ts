import { describe, expect, it } from "vitest";
import { extractCode, validCode } from "./parse.ts";

describe("extractCode", () => {
  it("reads JSON", () => {
    expect(extractCode('{"code":"ma32n"}')).toBe("MA32N");
  });
  it("reads fenced JSON with prose", () => {
    expect(extractCode('```json\nSure: {"code": "AB 12C"}\n```')).toBe("AB12C");
  });
  it("accepts the legacy key", () => {
    expect(extractCode('{"texto":"XY9Z"}')).toBe("XY9Z");
  });
  it("accepts a bare code", () => {
    expect(extractCode(' "QW7E8". ')).toBe("QW7E8");
  });
  it("rejects refusals", () => {
    expect(() => extractCode("I can't help with that CAPTCHA.")).toThrow();
  });
  it("validates length", () => {
    expect(validCode("AB")).toBe(false);
    expect(validCode("ABCDE")).toBe(true);
  });
});
