// Screenshot of the Client window, cropped to the Challenge image. This is the single allowed
// use of the screen (AGENTS.md): only so the model can read the code. The answer goes back
// through Client functions, never through synthetic input.
import { execFile } from "node:child_process";
import { promisify } from "node:util";

const run = promisify(execFile);

export interface HyprClient {
  address?: string;
  pid?: number;
  class?: string;
  mapped?: boolean;
  hidden?: boolean;
  at: [number, number];
  size: [number, number];
}

export type Rect = [x: number, y: number, w: number, h: number];

/** The Client window to capture: the one of `pid` when given (several Accounts may be open). */
export function pickWindow(clients: HyprClient[], pid?: number): HyprClient {
  const game = clients.filter(
    (c) => (c.class ?? "").toLowerCase().includes("elementclient") && c.mapped !== false && !c.hidden,
  );
  if (pid !== undefined) {
    const own = game.find((c) => c.pid === pid);
    if (!own) throw new Error(`Client window of pid ${pid} not found`);
    return own;
  }
  const [only] = game;
  if (game.length !== 1 || !only) throw new Error(`${game.length} Client windows and no pid: refusing to guess`);
  return only;
}

export async function clientWindow(pid?: number): Promise<Rect> {
  const { stdout } = await run("hyprctl", ["clients", "-j"], { timeout: 3000 });
  const w = pickWindow(JSON.parse(stdout) as HyprClient[], pid);
  const active = JSON.parse((await run("hyprctl", ["activewindow", "-j"], { timeout: 3000 })).stdout) as {
    address?: string;
  };
  if (w.address && active.address !== w.address) {
    // grim captures the composited screen: the window must be on top.
    await run("hyprctl", ["dispatch", `hl.dsp.focus({ window = "address:${w.address}" })`], {
      timeout: 3000,
    }).catch(() => undefined);
    await new Promise((r) => setTimeout(r, 350));
  }
  return [w.at[0], w.at[1], w.size[0], w.size[1]];
}

/** Captures the window and writes the image region (Client pixels) scaled 3x to `out`. */
export async function captureImage(imageRect: Rect, screenshot: string, out: string, pid?: number): Promise<void> {
  const [x, y, w, h] = await clientWindow(pid);
  await run("grim", ["-g", `${x},${y} ${w}x${h}`, screenshot], { timeout: 5000 });
  const [ix, iy, iw, ih] = imageRect;
  await run("magick", [screenshot, "-crop", `${iw}x${ih}+${ix}+${iy}`, "+repage", "-resize", "300%", out], {
    timeout: 5000,
  });
}
