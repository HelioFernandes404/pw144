// tcg-quest-planner: the Quest Planner (ADR 0009). For every quest.plan_request it asks the model
// to rank the eligible tasks and replies quest.plan; without it the Daemon takes the nearest task.
import { ask, DaemonClient, socketPath, type DaemonMessage } from "@tcg/shared";
import { parseArgs } from "node:util";
import { parsePlan, SYSTEM, userPrompt } from "./plan.ts";

const { values } = parseArgs({
  options: {
    account: { type: "string", default: "1" },
    root: { type: "string", default: process.cwd() },
    model: { type: "string", default: "claude-opus-5-5" },
    socket: { type: "string" },
  },
});
const account = Number(values.account);
let latest = 0;

function log(text: string): void {
  console.log(`${new Date().toISOString()} ${text}`);
}

async function plan(client: DaemonClient, req: DaemonMessage): Promise<void> {
  const id = Number(req.id ?? 0);
  latest = id;
  const ids = Array.isArray(req.candidates) ? req.candidates.map((c) => Number((c as { id?: unknown }).id)) : [];
  let ok = false;
  let r = { text: "", ms: 0, inputTokens: 0, outputTokens: 0, costUsd: 0 };
  try {
    r = await ask(SYSTEM, userPrompt(req), values.model, "tcg-quest-planner/0.1");
    const p = parsePlan(r.text, ids);
    ok = true;
    log(`#${id} ${p.order.join(",")} — ${p.why}`);
    if (id === latest) client.send({ type: "quest.plan", id, order: p.order, why: p.why });
  } catch (e) {
    log(`#${id} failed: ${e instanceof Error ? e.message : String(e)}`);
  }
  client.event("ai.call", {
    agent: "quest-planner",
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
      "quest-planner",
      "tcg-quest-planner",
    );
    try {
      await client.connect();
      log("connected to Daemon");
      await new Promise<void>((resolve) => {
        client.on("message", (msg) => {
          if (msg.type === "quest.plan_request") void plan(client, msg);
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
