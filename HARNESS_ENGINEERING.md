# Harness engineering

Which AI model or tool does which work on this project, and how to call it. Project map and code
rules: [AGENTS.md](AGENTS.md). Running the two WB characters: [docs/wb-operations.md](docs/wb-operations.md).

## Who does what

| Work | Who | How |
|---|---|---|
| Decide, write code, drive the game, verify | Claude Code (main session) | this repository |
| Long side work, such as writing a test suite | Claude subagent | a brief with goal, limits and files |
| Review of a batch of changes | Codex `gpt-6.3-astra`, effort high | `scripts/codex-review big "scope"` |
| Review of a small change | Codex `gpt-6.2-sol`, effort medium | `scripts/codex-review small "scope"` |
| Explain a decompiled function or a data layout | DeepSeek `deepseek-v4.1-flash` through pi, preset `re` | `/pi:delegate --preset re "task"` |
| Repetitive reading: logs, file sweeps, lists | same model, preset `chore` | `/pi:delegate --preset chore "task"` |

Rules for delegated work:

- Reviewers and pi presets are read-only: no file changes, and no contact with the running game.
- An answer from another model is a lead, not a fact. Check it against the code, the asm or the live
  game first. A reverse engineering claim stays `hypothesis` until then (AGENTS.md).
- Give the whole input. A decompilation cut in the middle made both DeepSeek models answer "cannot tell".
- Never send passwords, keys, the Client's command line or personal data. pi sends its input to the
  `opencode-go` provider, Codex to OpenAI.
- Confirm each review finding before fixing it, and add a test with the fix.
- Codex's review after every reply (its stop-time gate) stays off: ask for a review per batch.

## Setup on a new machine

- Codex: plugin `codex@openai-codex`; check with `/codex:setup`.
- pi: installed with a provider logged in, then one command at a time:
  `/plugin marketplace add slipros/pi-plugin-cc`, `/plugin install pi@pi-tools`, `/reload-plugins`.
- pi presets live outside git, in `~/.claude/pi/config.json`:

```json
{
  "presets": {
    "re":    { "model": "opencode-go/deepseek-v4.1-flash", "thinking": "medium", "tools": "read,grep,find,ls",
               "readOnly": true, "timeoutMs": 300000, "budget": { "maxCostUsd": 0.5, "maxTurns": 25 } },
    "chore": { "model": "opencode-go/deepseek-v4.1-flash", "thinking": "low", "tools": "read,grep,find,ls",
               "readOnly": true, "timeoutMs": 300000, "budget": { "maxCostUsd": 0.5, "maxTurns": 25 } }
  }
}
```

- Ghidra: use the project's analysed database (`scripts/re`, `scripts/re-serve`) and give the text to
  pi. The `pi-ghidra` package would import and analyse the Client again from zero.
