// JSON-lines client for the Daemon's Unix socket (docs/protocol/socket.md).
import { createConnection, type Socket } from "node:net";
import { EventEmitter } from "node:events";
import type { EventMap, EventName } from "./events.generated.ts";

export const SOCKET_PROTOCOL = 1;

export type DaemonMessage = { type: string } & Record<string, unknown>;

export function socketPath(root: string, account: number): string {
  return `${root}/runs/account-${account}/account-${account}.sock`;
}

export class DaemonClient extends EventEmitter<{ message: [DaemonMessage]; close: [] }> {
  private socket: Socket | undefined;
  private buffer = "";

  private readonly path: string;
  private readonly role: string;
  private readonly name: string;

  constructor(path: string, role: string, name: string) {
    super();
    this.path = path;
    this.role = role;
    this.name = name;
  }

  async connect(): Promise<void> {
    await new Promise<void>((resolve, reject) => {
      const s = createConnection(this.path);
      s.once("connect", () => {
        resolve();
      });
      s.once("error", reject);
      s.setEncoding("utf8");
      s.on("data", (chunk: string) => {
        this.onData(chunk);
      });
      s.on("close", () => {
        this.emit("close");
      });
      this.socket = s;
    });
    this.socket?.removeAllListeners("error");
    this.socket?.on("error", () => this.socket?.destroy());
    this.send({ type: "hello", protocol: SOCKET_PROTOCOL, role: this.role, name: this.name });
  }

  send(message: DaemonMessage): void {
    this.socket?.write(JSON.stringify(message) + "\n");
  }

  /** Events go to the Daemon's single log; only names declared in events.toml are accepted. */
  event<N extends EventName>(event: N, fields: EventMap[N]): void {
    this.send({ type: "event", event, fields });
  }

  close(): void {
    this.socket?.end();
  }

  private onData(chunk: string): void {
    this.buffer += chunk;
    let nl: number;
    while ((nl = this.buffer.indexOf("\n")) >= 0) {
      const line = this.buffer.slice(0, nl);
      this.buffer = this.buffer.slice(nl + 1);
      try {
        const msg = JSON.parse(line) as DaemonMessage;
        if (typeof msg.type === "string") this.emit("message", msg);
      } catch {
        // ignore malformed lines
      }
    }
  }
}
