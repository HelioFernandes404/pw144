# Ghidra helpers

pyghidra scripts against an analyzed project of the original `ELEMENTCLIENT.EXE` (build 2457).
The project lives outside git (`/tmp/re/proj`, created with Ghidra 12.2 auto-analysis; helper
module `/tmp/re/lib.py`). Run with the pyghidra venv:

```bash
cd /tmp/re && ~/.omp/ghidra/pyghidra-3.2.0/bin/python <repo>/re/ghidra/decomp.py 0xb3b420 callers:0xc77ce0
~/.omp/ghidra/pyghidra-3.2.0/bin/python <repo>/re/ghidra/disasm.py 0xb3b4b0 0xb3b560
~/.omp/ghidra/pyghidra-3.2.0/bin/python <repo>/re/ghidra/lua_api.py "some string"   # string → referencing functions
```
