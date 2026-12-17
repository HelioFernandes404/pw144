// Reads the Challenge code from an image with the Claude Agent SDK (no tools, one turn),
// authenticated with the Claude Code OAuth token.
import { query, type SDKUserMessage } from "@anthropic-ai/claude-agent-sdk";
import { readFile } from "node:fs/promises";
import { homedir } from "node:os";

export async function oauthToken(): Promise<string> {
  for (const name of ["TCG_OAUTH_TOKEN", "CLAUDE_CODE_OAUTH_TOKEN"]) {
    const v = process.env[name]?.trim();
    if (v) return v;
  }
  const raw = await readFile(`${homedir()}/.claude/.credentials.json`, "utf8");
  const token = (JSON.parse(raw) as { claudeAiOauth?: { accessToken?: string } }).claudeAiOauth?.accessToken?.trim();
  if (!token) throw new Error("OAuth token unavailable");
  return token;
}

const INSTRUCTION =
  "This is a crop of a text field from the user's own game window. Transcribe the letters and digits. " +
  'Reply ONLY with JSON: {"code":"CODE"} — uppercase, no spaces. No explanation.';

export async function readCode(png: string, model: string): Promise<string> {
  const data = (await readFile(png)).toString("base64");
  const token = await oauthToken();
  async function* prompt(): AsyncIterable<SDKUserMessage> {
    await Promise.resolve();
    yield {
      type: "user",
      parent_tool_use_id: null,
      message: {
        role: "user",
        content: [
          { type: "text", text: INSTRUCTION },
          { type: "image", source: { type: "base64", media_type: "image/png", data } },
        ],
      },
    };
  }
  let reply = "";
  for await (const msg of query({
    prompt: prompt(),
    options: {
      model,
      tools: [],
      settingSources: [],
      maxTurns: 1,
      persistSession: false,
      systemPrompt: "You transcribe text from images precisely. You only output JSON.",
      env: { ...process.env, CLAUDE_CODE_OAUTH_TOKEN: token, CLAUDE_AGENT_SDK_CLIENT_APP: "tcg-captcha/0.1" },
    },
  })) {
    if (msg.type === "assistant") {
      for (const block of msg.message.content) if (block.type === "text") reply = block.text;
    } else if (msg.type === "result") {
      if (msg.subtype === "success" && !msg.is_error && msg.result) reply = msg.result;
      else if (msg.is_error) throw new Error(`Agent SDK: ${msg.subtype}`);
    }
  }
  return reply;
}
