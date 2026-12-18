// tcg-navigator: the Navigator advisor (ADR 0009). For every nav.advise request it asks the model
// for one action from the closed menu and replies nav.advice; the Daemon validates and executes it.
import { ask, DaemonClient, socketPath, type DaemonMessage } from "@tcg/shared";
import { parseArgs } from "node:util";
import { parseAdvice, SYSTEM, userPrompt } from "./advice.ts";

const { values } = parseArgs({
  options: {
    account: { type: "string", default: "1" },
    root: { type: "string", default: process.cwd() },
    model: { type: "string", default: "claude-opus-5-5" },
    socket: { type: "string" },
  },
});
const account = Number(values.account);

function log(text: string): void {
  console.log(`${new Date().toISOString()} ${text}`);
}

async function advise(client: DaemonClient, req: DaemonMessage): Promise<void> {
  const id = Number(req.id ?? 0);
  const situation = (req.situation ?? {}) as Record<string, unknown>;
  let ok = false;
  let r = { text: "", ms: 0, inputTokens: 0, outputTokens: 0, costUsd: 0 };
  try {
    r = await ask(SYSTEM, userPrompt(situation), values.model, "tcg-navigator/0.1");
    const a = parseAdvice(r.text);
    ok = true;
    log(`#${id} ${a.action} ${a.x} ${a.z} — ${a.why}`);
    client.send({ type: "nav.advice", id, ...a });
  } catch (e) {
    log(`#${id} failed: ${e instanceof Error ? e.message : String(e)}`);
    client.send({ type: "nav.advice", id, action: "give_up", x: 0, z: 0, r: 0, ms: 0, why: "advisor error" });
  }
  client.event("ai.call", {
    agent: "navigator",
    model: values.model,
    ms: r.ms,
    input_tokens: r.inputTokens,
    output_tokens: r.outputTokens,
    cost_usd: r.costUsd,
    ok,
  });
}

async function main(): Promise<void> {
  for (;;) {
    const client = new DaemonClient(
      values.socket ?? socketPath(values.root, account),
      "navigator-advisor",
      "tcg-navigator",
    );
    try {
      await client.connect();
      log("connected to Daemon");
      await new Promise<void>((resolve) => {
        client.on("message", (msg) => {
          if (msg.type === "nav.advise") void advise(client, msg);
          else if (msg.type === "hello" && msg.error) log(`Daemon refused: ${JSON.stringify(msg.error)}`);
        });
        client.on("close", resolve);
      });
      log("Daemon closed the connection");
    } catch (e) {
      log(`Daemon not reachable: ${e instanceof Error ? e.message : String(e)}`);
    }
    await new Promise((res) => setTimeout(res, 5000));
  }
}

void main();
