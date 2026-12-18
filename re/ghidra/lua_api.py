# Finds the Lua 5.1 C API inside ELEMENTCLIENT.EXE (statically linked) by its string anchors.
# Usage: python3 lua_api.py   (scripts/re re/ghidra/lua_api.py; see re/ghidra/README.md)
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from lib import *  # noqa

proj = openproj()
p, c = getprog(proj)
mem = p.getMemory()
fm = p.getFunctionManager()
rm = p.getReferenceManager()
af = p.getAddressFactory().getDefaultAddressSpace()

def find_string(s):
    out = []
    data = s.encode() + b"\x00"
    start = mem.getMinAddress()
    while True:
        a = mem.findBytes(start, data, None, True, ConsoleTaskMonitor())
        if a is None:
            break
        out.append(a)
        start = a.add(1)
    return out

for s in sys.argv[1:]:
    for a in find_string(s):
        print("STR", repr(s), a)
        for r in rm.getReferencesTo(a):
            f = fm.getFunctionContaining(r.getFromAddress())
            print("   from", r.getFromAddress(), f.getName() if f else None, f.getEntryPoint() if f else "")
