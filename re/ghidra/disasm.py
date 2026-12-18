# Disassemble: python3 disasm.py 0xSTART 0xEND
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from lib import *  # noqa

proj = openproj()
p, c = getprog(proj)
af = p.getAddressFactory().getDefaultAddressSpace()
listing = p.getListing()
start, end = int(sys.argv[1], 16), int(sys.argv[2], 16)
it = listing.getInstructions(af.getAddress(start), True)
while it.hasNext():
    ins = it.next()
    if ins.getAddress().getOffset() > end:
        break
    print(ins.getAddress(), ins)
