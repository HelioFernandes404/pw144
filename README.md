# The Classic Games

**A white-box automation system for a 32-bit Windows game running under Wine on Linux.** A C++20 daemon reads the
game's memory, decides, and acts by calling the game's own functions. No screen scraping and no simulated input
drive its decisions.

It is a personal study of reverse engineering, systems programming and AI-assisted development on a target that
has no source, no API and no documentation: Perfect World 1.4.4 (`ELEMENTCLIENT.EXE` build 2457).

| | |
|---|---|
| Reverse engineering | 309 confirmed symbols and 34 notes, each claim marked with its source |
| Code | C++20 daemon and CLI, a MinGW i686 payload, TypeScript AI processes, Python tooling |
| Tests | 476 C++ test cases (4,232 assertions), 109 for the quest runner, 22 in TypeScript |
| Decisions | 9 [architecture decision records](docs/adr) |

## How it works

```mermaid
flowchart LR
  subgraph Wine
    C[Game client] --- P[Payload<br/>version.dll proxy]
  end
  D[Daemon tcgd<br/>C++20] -- reads /proc/PID/mem --> C
  D -- commands, TCP --> P
  P -- native calls on the UI thread --> C
  D <-- Unix socket, JSON --> CLI[tcg CLI and scripts]
  D <-- facts and advice --> AI[AI processes<br/>TypeScript]
  D --> L[(JSONL events,<br/>snapshots, dumps)]
```

- **The daemon decides, the payload executes.** Every behaviour can be tested in C++ with a synthetic memory image
  and a fake executor ([ADR 0008](docs/adr/0008-decisions-in-the-daemon-executors-in-the-client.md)).
- **AI processes only advise.** They get structured facts, the daemon validates each answer, and it keeps working
  without the advisors ([ADR 0009](docs/adr/0009-two-advisor-ais.md)). The one exception to "facts, never pictures" is the
  game's own image challenge.
- **One source of truth for memory.** `re/symbols.toml` generates the C++ offsets, and only `confirmed` entries
  reach the code.
- **Logs are written for machines first.** Each event is declared once in a schema that generates the C++ and
  TypeScript types and the docs ([ADR 0007](docs/adr/0007-observability-for-ai.md)).

## Worth a look

**Every floor of a 3D world, from the game's files.** The collision format was worked out from the binary: 374,194
convex hulls. An offline probe lists every floor at a point and the distance to the first wall. Against the game's own
ray, 29 of 33 floors agreed within 0.15 m; the other four are documented too.
[Notes](re/notes/world-obstacles.md) · [code](core/game/obstacles.cpp)

**A travel planner that compares seconds.** Teleport, mount, flight and walking are priced from the real ground path
and the lowest free flight height. Over 65 recorded trips it estimates 70 minutes where 98 were spent. That is an
estimate, not yet a measured gain. [Design and use cases](docs/design/itinerary.md) · [code](core/features/itinerary.cpp)

**Native calls into a closed binary.** The payload verifies the build before it does anything, then runs one command
at a time on the client's UI thread. [Protocol](docs/protocol/payload.md) · [notes](re/notes/native-calls.md)

**Working with AI agents.** Which model writes, reviews and reads decompiled code, and why another model's answer is
treated as a lead and not a fact. [Harness engineering](HARNESS_ENGINEERING.md) · [agent rules](AGENTS.md)

## Build

Linux, CMake, Ninja and a C++20 compiler. The game is not needed: 29 of the 476 C++ test cases read its files and are
skipped without them.

```bash
cmake -S . -B build -G Ninja && ninja -C build
build/core/tests/tcg_tests
```

`scripts/check` runs everything: format, warnings as errors, clang-tidy, and the C++, Python, Lua and TypeScript
checks. It also needs MinGW i686, luacheck and pnpm.

## Map

| Path | What |
|---|---|
| [`core/`](core) | Daemon, CLI, game model, features and tests |
| [`payload/`](payload) | The DLL inside the client |
| [`ai/`](ai) | Challenge solver, quest planner, navigation advisor |
| [`re/`](re) | Symbols, notes and Ghidra scripts |
| [`docs/`](docs) | Decisions, protocols, designs, event reference |

Vocabulary: [GLOSSARY.md](GLOSSARY.md). History: [CHANGELOG.md](CHANGELOG.md).

## Scope and limits

- Version 0.x, for one build of one client. The 24-hour unattended run is still an open goal ([TODO](TODO.md)).
- The game client is not included. This project is not affiliated with or endorsed by the game's owners or any
  server; names and game data belong to their owners.
- Automation breaks the rules of most game servers and can get an account banned. This is published to be read and
  studied, not as a service or a ready-made bot.

## License

[MIT](LICENSE) for this project's own code and documentation. It does not cover the game's scripts and data in
`reference/` and `re/data/`, which belong to the game's owners, nor the libraries in `third_party/`, which keep their
own licenses.
