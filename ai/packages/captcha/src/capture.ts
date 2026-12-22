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
  visible?: boolean;
  floating?: boolean;
  pinned?: boolean;
  fullscreen?: number;
  at: [number, number];
  size: [number, number];
  workspace?: { id?: number; name?: string };
}

interface HyprActive {
  address?: string;
  workspace?: { id?: number; name?: string };
}

export type Rect = [x: number, y: number, w: number, h: number];

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

async function hypr<T>(args: string[]): Promise<T> {
  const { stdout } = await run("hyprctl", args, { timeout: 3000 });
  return JSON.parse(stdout) as T;
}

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

function overlaps(a: HyprClient, b: HyprClient): boolean {
  const [ax, ay] = a.at;
  const [aw, ah] = a.size;
  const [bx, by] = b.at;
  const [bw, bh] = b.size;
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/** A floating/pinned/fullscreen window over the Client would end up in grim's pixels. */
export function findCover(target: HyprClient, clients: HyprClient[]): HyprClient | undefined {
  const workspace = target.workspace?.id;
  return clients.find(
    (c) =>
      c.address !== target.address &&
      (workspace === undefined || c.workspace?.id === workspace) &&
      c.mapped !== false &&
      !c.hidden &&
      c.visible !== false &&
      (c.floating === true || c.pinned === true || (c.fullscreen ?? 0) > 0) &&
      overlaps(target, c),
  );
}

/**
 * Brings the Client window on screen and returns its fresh rect. The Client lives on workspace 1
 * ("1 silent" window rule); when another workspace is active `hl.dsp.focus({ window = ... })`
 * alone leaves it there, so grim captures the desktop wallpaper. Focus the workspace first, then
 * the window, and require that Hyprland reports it focused and visible before capturing.
 */
async function activateWindow(w: HyprClient): Promise<HyprClient> {
  const address = w.address;
  if (!address) throw new Error("Client window has no address");
  for (let attempt = 0; attempt < 4; ++attempt) {
    const active = await hypr<HyprActive>(["activewindow", "-j"]);
    const clients = await hypr<HyprClient[]>(["clients", "-j"]);
    const fresh = clients.find((c) => c.address === address);
    if (!fresh || fresh.mapped === false || fresh.hidden) throw new Error(`Client window ${address} disappeared`);
    if (active.address === address && fresh.visible !== false) return fresh;
    const workspace = fresh.workspace?.id;
    if (workspace !== undefined && active.workspace?.id !== workspace) {
      await run("hyprctl", ["dispatch", `hl.dsp.focus({ workspace = ${workspace} })`], { timeout: 3000 });
      await sleep(250);
    }
    await run("hyprctl", ["dispatch", `hl.dsp.focus({ window = "address:${address}" })`], { timeout: 3000 });
    await sleep(300);
  }
  throw new Error(`Client window ${address} (pid ${w.pid}) could not be focused or is not visible`);
}

async function restoreFocus(address: string | undefined, workspace: number | undefined): Promise<void> {
  if (address) {
    try {
      await run("hyprctl", ["dispatch", `hl.dsp.focus({ window = "address:${address}" })`], { timeout: 3000 });
      return;
    } catch {
      // the previous window may have closed; fall back to its workspace
    }
  }
  if (workspace !== undefined) {
    await run("hyprctl", ["dispatch", `hl.dsp.focus({ workspace = ${workspace} })`], { timeout: 3000 }).catch(
      () => undefined,
    );
  }
}

/** Captures the window and writes the image region (Client pixels) scaled 3x to `out`. */
export async function captureImage(imageRect: Rect, screenshot: string, out: string, pid?: number): Promise<void> {
  const clients = await hypr<HyprClient[]>(["clients", "-j"]);
  const target = pickWindow(clients, pid);
  const before = await hypr<HyprActive>(["activewindow", "-j"]);
  const beforeWorkspace = (await hypr<{ id?: number }>(["activeworkspace", "-j"])).id;
  const w = await activateWindow(target);
  try {
    const current = await hypr<HyprClient[]>(["clients", "-j"]);
    const cover = findCover(w, current);
    if (cover) throw new Error(`Client window covered by ${cover.class ?? cover.address ?? "another window"}`);
    const [x, y] = w.at;
    const [width, height] = w.size;
    await run("grim", ["-g", `${x},${y} ${width}x${height}`, screenshot], { timeout: 5000 });
    const [ix, iy, iw, ih] = imageRect;
    await run("magick", [screenshot, "-crop", `${iw}x${ih}+${ix}+${iy}`, "+repage", "-resize", "300%", out], {
      timeout: 5000,
    });
  } finally {
    if (before.address !== target.address) await restoreFocus(before.address, beforeWorkspace);
  }
}

/** Converts the Payload's PPM Challenge image to the PNG crop the model reads (no screen). */
export async function convertImage(src: string, out: string): Promise<void> {
  await run("magick", [src, "-resize", "300%", out], { timeout: 5000 });
}
