# Decompile functions: python3 decomp.py 0xADDR [...]; "callers:0xADDR" lists callers.
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from lib import *  # noqa

proj = openproj()
p, c = getprog(proj)
fm = p.getFunctionManager()
af = p.getAddressFactory().getDefaultAddressSpace()
for arg in sys.argv[1:]:
    if arg.startswith("callers:"):
        a = af.getAddress(int(arg[8:], 16))
        f = fm.getFunctionAt(a)
        print("== callers of", arg[8:])
        seen = set()
        for r in p.getReferenceManager().getReferencesTo(a):
            g = fm.getFunctionContaining(r.getFromAddress())
            if g and g.getEntryPoint() not in seen:
                seen.add(g.getEntryPoint())
                print("  ", g.getEntryPoint(), g.getName(), "size", g.getBody().getNumAddresses())
        continue
    print("=" * 20, arg)
    print(decomp(p, int(arg, 16)))
