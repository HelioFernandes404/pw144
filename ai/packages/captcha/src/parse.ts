// Turns a model reply into a Challenge code. Models sometimes wrap JSON in fences, add prose,
// or answer with the bare code: accept all three, reject anything else.
export function extractCode(reply: string): string {
  let text = reply.trim();
  if (text.startsWith("```")) {
    text = text.replace(/^```[a-zA-Z]*\s*/, "").replace(/\s*```$/, "");
  }
  for (let i = text.indexOf("{"); i >= 0; i = text.indexOf("{", i + 1)) {
    for (let j = text.lastIndexOf("}"); j > i; j = text.lastIndexOf("}", j - 1)) {
      try {
        const obj: unknown = JSON.parse(text.slice(i, j + 1));
        if (obj && typeof obj === "object") {
          const record = obj as Record<string, unknown>;
          const value = record.code ?? record.texto;
          if (typeof value === "string") return normalize(value);
        }
      } catch {
        // keep scanning
      }
    }
  }
  const bare = /^[\s"'`]*([A-Za-z0-9]{3,10})[\s"'`.]*$/.exec(text);
  if (bare?.[1]) return normalize(bare[1]);
  throw new Error(`no code in reply: ${JSON.stringify(text.slice(0, 80))}`);
}

export function normalize(code: string): string {
  return code.toUpperCase().replace(/[^A-Z0-9]/g, "");
}

export function validCode(code: string): boolean {
  return code.length >= 3 && code.length <= 10;
}
