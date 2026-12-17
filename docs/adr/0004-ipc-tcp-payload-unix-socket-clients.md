# IPC: TCP loopback to the Payload, Unix sockets for local clients

The Daemon is the single owner of state. It talks to the Payload (Windows code inside the Client under Wine) over TCP on 127.0.0.1 with small length-prefixed binary messages, because Wine maps Winsock to Linux sockets and file-based messaging already caused partial reads. The UI app and the TypeScript AI packages talk to the Daemon over a per-account Unix domain socket with JSON lines, so traffic is human-readable when debugging. Every protocol carries a version in its handshake and is specified in `docs/protocol/`. The Lua Bridge keeps its file protocol until it is removed.

## Considered Options

- Shared memory (mapped file) with the Payload: fastest, rejected for synchronisation complexity at a few commands per second.
- Files (current Bridge): rejected, slow and not atomic.
