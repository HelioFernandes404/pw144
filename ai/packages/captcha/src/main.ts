// tcg-captcha: Challenge solver for one Account. Connects to the Daemon socket, and for every
// challenge.solve request captures the image, asks the model, and replies challenge.answer or
// challenge.error. The Daemon types the code with SetItemText and confirms (OnCommand).
import { DaemonClient, socketPath, type DaemonMessage } from "@tcg/shared";
import { mkdir } from "node:fs/promises";
import { parseArgs } from "node:util";
import { captureImage, convertImage, type Rect } from "./capture.ts";
import { extractCode, isRefusal, validCode } from "./parse.ts";
import { readCode } from "./vision.ts";

const { values } = parseArgs({
  options: {
    account: { type: "string", default: "1" },
    root: { type: "string", default: process.cwd() },
    model: { type: "string", default: "sonnet" },
    socket: { type: "string" },
  },
});
const account = Number(values.account);
const root = values.root;
const work = `${root}/runs/account-${account}/challenge`;
const alternate: Record<string, string> = { opus: "sonnet", sonnet: "sonnet" };
const refused = new Set<string>();

function log(text: string): void {
  console.log(`${new Date().toISOString()} ${text}`);
}

function isRect(v: unknown): v is Rect {
  return Array.isArray(v) && v.length === 4 && v.every((n) => typeof n === "number");
}

// Sonnet goes first: it read every valid crop, while Opus refused most of them as a CAPTCHA.
// Retries with a fresh image stay on Sonnet; falling into Opus just burns an attempt on a
// refusal. An explicit --model opus still starts there, then falls back to Sonnet.
function modelFor(id: string, attempt: number): string {
  if (refused.has(id)) return "sonnet";
  if (attempt % 2 === 1) return values.model;
  return alternate[values.model] ?? "sonnet";
}

async function solve(client: DaemonClient, req: DaemonMessage): Promise<void> {
  const id = typeof req.challenge_id === "string" ? req.challenge_id : "";
  const attempt = Number(req.attempt ?? 0);
  const model = modelFor(id, attempt);
  const started = Date.now();
  try {
    const stamp = `${id}-${attempt}`;
    const crop = `${work}/${stamp}-code.png`;
    const imagePath = typeof req.image_path === "string" ? req.image_path : "";
    if (imagePath) {
      await convertImage(imagePath, crop);
    } else {
      if (!isRect(req.image_rect)) throw new Error("no image_rect (EC.log line missing)");
      const pid = typeof req.pid === "number" ? req.pid : undefined;
      await captureImage(req.image_rect, `${work}/${stamp}-screen.png`, crop, pid);
    }
    const code = extractCode(await readCode(crop, model));
    if (!validCode(code)) throw new Error(`invalid code: ${JSON.stringify(code)}`);
    refused.delete(id);
    log(`${id} #${attempt} ${model}: ${code} (${Date.now() - started} ms)`);
    client.send({ type: "challenge.answer", challenge_id: id, attempt, code, model, latency_ms: Date.now() - started });
  } catch (e) {
    const error = e instanceof Error ? e.message : String(e);
    if (isRefusal(error)) refused.add(id);
    else refused.delete(id);
    log(`${id} #${attempt} ${model} failed: ${error}`);
    client.send({ type: "challenge.error", challenge_id: id, attempt, model, error: error.slice(0, 300) });
  }
}

async function main(): Promise<void> {
  await mkdir(work, { recursive: true });
  for (;;) {
    const client = new DaemonClient(values.socket ?? socketPath(root, account), "challenge-solver", "tcg-captcha");
    try {
      await client.connect();
      log("connected to Daemon");
      await new Promise<void>((resolve) => {
        client.on("message", (msg) => {
          if (msg.type === "challenge.solve") void solve(client, msg);
          else if (msg.type === "hello" && msg.error) log(`Daemon refused: ${JSON.stringify(msg.error)}`);
        });
        client.on("close", resolve);
      });
      log("Daemon closed the connection");
    } catch (e) {
      log(`Daemon not reachable: ${e instanceof Error ? e.message : String(e)}`);
    }
    await new Promise((r) => setTimeout(r, 5000));
  }
}

void main();
