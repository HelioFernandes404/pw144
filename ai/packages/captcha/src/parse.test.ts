import { describe, expect, it } from "vitest";
import { extractCode, isRefusal, validCode } from "./parse.ts";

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
  it("rejects empty or null codes", () => {
    expect(() => extractCode('{"code":""}')).toThrow(/no code/);
    expect(() => extractCode('{"code":null,"error":"CAPTCHA"}')).toThrow(/no code/);
    expect(() => extractCode('{"code":"---"}')).toThrow(/no code/);
  });
  it("recognizes model refusals, not empty codes", () => {
    expect(isRefusal('no code in reply: "I can\'t transcribe this CAPTCHA"')).toBe(true);
    expect(isRefusal('no code in reply: {"code":""}')).toBe(false);
  });
  it("validates length", () => {
    expect(validCode("AB")).toBe(false);
    expect(validCode("ABCDE")).toBe(true);
  });
});
