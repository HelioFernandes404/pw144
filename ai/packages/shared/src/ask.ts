// One model call through the Claude Agent SDK (no tools, one turn), authenticated with the Claude
// Code OAuth token, as the Challenge solver does. Returns the text and what it cost.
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

export interface AskResult {
  text: string;
  ms: number;
  inputTokens: number;
  outputTokens: number;
  costUsd: number;
}

export async function ask(system: string, user: string, model: string, app: string): Promise<AskResult> {
  const token = await oauthToken();
  const started = Date.now();
  async function* prompt(): AsyncIterable<SDKUserMessage> {
    await Promise.resolve();
    yield {
      type: "user",
      parent_tool_use_id: null,
      message: { role: "user", content: [{ type: "text", text: user }] },
    };
  }
  const out: AskResult = { text: "", ms: 0, inputTokens: 0, outputTokens: 0, costUsd: 0 };
  for await (const msg of query({
    prompt: prompt(),
    options: {
      model,
      tools: [],
      settingSources: [],
      maxTurns: 1,
      persistSession: false,
      systemPrompt: system,
      env: { ...process.env, CLAUDE_CODE_OAUTH_TOKEN: token, CLAUDE_AGENT_SDK_CLIENT_APP: app },
    },
  })) {
    if (msg.type === "assistant") {
      for (const block of msg.message.content) if (block.type === "text") out.text = block.text;
    } else if (msg.type === "result") {
      if (msg.subtype === "success" && !msg.is_error && msg.result) out.text = msg.result;
      const usage = (
        msg as {
          usage?: {
            input_tokens?: number;
            output_tokens?: number;
            cache_read_input_tokens?: number;
            cache_creation_input_tokens?: number;
          };
        }
      ).usage;
      // cached prompt tokens are input too (billed at their own rates; cost_usd is exact)
      out.inputTokens =
        (usage?.input_tokens ?? 0) + (usage?.cache_read_input_tokens ?? 0) + (usage?.cache_creation_input_tokens ?? 0);
      out.outputTokens = usage?.output_tokens ?? 0;
      out.costUsd = (msg as { total_cost_usd?: number }).total_cost_usd ?? 0;
      if (msg.is_error) throw new Error(`Agent SDK: ${msg.subtype}`);
    }
  }
  out.ms = Date.now() - started;
  return out;
}
