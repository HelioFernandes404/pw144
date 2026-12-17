// Screenshot of the Client window, cropped to the Challenge image. This is the single allowed
// use of the screen (AGENTS.md): only so the model can read the code. The answer goes back
// through Client functions, never through synthetic input.
import { execFile } from "node:child_process";
import { promisify } from "node:util";

const run = promisify(execFile);

interface HyprClient {
  class?: string;
  mapped?: boolean;
  hidden?: boolean;
  at: [number, number];
  size: [number, number];
}

export type Rect = [x: number, y: number, w: number, h: number];

export async function clientWindow(windowClass = "elementclient.exe"): Promise<Rect> {
  const { stdout } = await run("hyprctl", ["clients", "-j"], { timeout: 3000 });
  const clients = (JSON.parse(stdout) as HyprClient[]).filter(
    (c) => (c.class ?? "").toLowerCase().includes("elementclient") && c.mapped !== false && !c.hidden,
  );
  if (clients.length === 0) throw new Error("Client window not found");
  const w = clients.reduce((a, b) => (a.size[0] * a.size[1] >= b.size[0] * b.size[1] ? a : b));
  const active = JSON.parse((await run("hyprctl", ["activewindow", "-j"], { timeout: 3000 })).stdout) as {
    class?: string;
  };
  if (active.class !== windowClass) {
    // grim captures the composited screen: the window must be on top.
    await run("hyprctl", ["dispatch", `hl.dsp.focus({ window = "class:^(${windowClass})$" })`], {
      timeout: 3000,
    }).catch(() => undefined);
    await new Promise((r) => setTimeout(r, 350));
  }
  return [w.at[0], w.at[1], w.size[0], w.size[1]];
}

/** Captures the window and writes the image region (Client pixels) scaled 3x to `out`. */
export async function captureImage(imageRect: Rect, screenshot: string, out: string): Promise<void> {
  const [x, y, w, h] = await clientWindow();
  await run("grim", ["-g", `${x},${y} ${w}x${h}`, screenshot], { timeout: 5000 });
  const [ix, iy, iw, ih] = imageRect;
  await run("magick", [screenshot, "-crop", `${iw}x${ih}+${ix}+${iy}`, "+repage", "-resize", "300%", out], {
    timeout: 5000,
  });
}
