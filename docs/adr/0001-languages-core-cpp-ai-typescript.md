# Core in C++, AI in TypeScript, Lua only as an interim bridge

Everything in the Core (memory reading, code injection, supervision, tooling and game formats such as PCK/`elements.data`) is written in C++; anything that needs AI (CaptchaMina and future features) is TypeScript using the Claude Agent SDK, which is more mature than the Python one. Python leaves the project. Assembly is used for Client patches and hooks. The Lua Bridge (`autogather.lua`) stays only until native code injected into the Client can execute actions instead.

## Considered Options

- Keep Python in the Core: rejected, it became the bottleneck (memory reading, supervision).
- CaptchaMina in C++ calling the HTTP API directly: rejected, loses the SDK and Claude Code auth.
- Keep Lua as the permanent executor: rejected in favour of native injection, to move logic out of the Client and reach functions Lua does not expose.
