# Reverse-engineering toolchain

Everything lives in the repo (outside git: `.tools/`, `re/.venv/`):

```bash
scripts/re-setup                          # JDK + Ghidra 12.2 (pinned, sha256), uv env, analyzed project
scripts/re-setup --import-project DIR     # reuse an already analyzed Ghidra project
scripts/re re/ghidra/decomp.py 0xb3b420 callers:0xc77ce0   # decompile / list callers
scripts/re re/ghidra/disasm.py 0xb3b4b0 0xb3b560           # Ghidra listing of a range
scripts/re re/ghidra/lua_api.py "some string"              # string -> referencing functions
scripts/re re/pe.py dis 0x5cab40 64                        # quick disassembly, no Ghidra (Capstone)
scripts/re re/pe.py str "Configs\\Coord_data.txt"           # VA of a string (LIEF)
scripts/re python                                          # REPL with pyghidra, capstone, lief
```

Python deps are locked in `re/pyproject.toml` / `re/uv.lock`. The Ghidra project analyzes the
**original** `ELEMENTCLIENT.EXE` (sha256 checked) in place, read-only.
