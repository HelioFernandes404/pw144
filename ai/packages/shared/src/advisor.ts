// Shared by the advisor AIs (ADR 0009): parse the model's JSON reply.
export function extractJson(text: string): Record<string, unknown> {
  const start = text.indexOf("{");
  const end = text.lastIndexOf("}");
  if (start < 0 || end <= start) throw new Error("no JSON object in the reply");
  const v: unknown = JSON.parse(text.slice(start, end + 1));
  if (typeof v !== "object" || v === null || Array.isArray(v)) throw new Error("reply is not a JSON object");
  return v as Record<string, unknown>;
}
