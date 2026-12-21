# Applies re/symbols.toml names to the Ghidra project, so decompiler output shows known names.
#   scripts/re re/ghidra/apply_symbols.py            # dry run: what would change
#   scripts/re re/ghidra/apply_symbols.py --write    # rename + plate comments, then save
#   scripts/re re/ghidra/apply_symbols.py --unknown  # names set in Ghidra that symbols.toml lacks
# Needs the project to itself: stop scripts/re-serve first. symbols.toml stays the source of
# truth; hypotheses get the "hyp_" prefix, deprecated entries are skipped.
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from lib import getprog, openproj  # noqa: E402
from symbols import load_file  # noqa: E402

import pyghidra  # noqa: E402
from ghidra.program.model.listing import CodeUnit  # noqa: E402
from ghidra.program.model.symbol import SourceType  # noqa: E402

TOML = Path(__file__).resolve().parents[1] / "symbols.toml"
write = "--write" in sys.argv
proj = openproj()
prog, consumer = getprog(proj)
space = prog.getAddressFactory().getDefaultAddressSpace()
fm, st, listing = prog.getFunctionManager(), prog.getSymbolTable(), prog.getListing()
syms = load_file(TOML)

if "--unknown" in sys.argv:
    known = {s.address for s in syms}
    for f in fm.getFunctions(True):
        if f.getSymbol().getSource() == SourceType.USER_DEFINED and f.getEntryPoint().getOffset() not in known:
            print(f"{f.getEntryPoint()}  {f.getName()}")
    prog.release(consumer)
    sys.exit(0)

changes = 0
with pyghidra.transaction(prog, "apply symbols.toml"):
    for s in syms:
        a = space.getAddress(s.address)
        fn = fm.getFunctionAt(a)
        cur = fn.getName() if fn else (st.getPrimarySymbol(a).getName() if st.getPrimarySymbol(a) else None)
        rename = cur != s.name
        recomment = listing.getComment(CodeUnit.PLATE_COMMENT, a) != s.comment
        if not (rename or recomment):
            continue
        where = "function" if fn else "label"
        print(f"{s.address:#010x}  {where:8}  {cur or '-'} -> {s.name}{'' if rename else '  (comment)'}")
        changes += 1
        if not write:
            continue
        if rename and fn:
            fn.setName(s.name, SourceType.USER_DEFINED)
        elif rename:
            st.createLabel(a, s.name, SourceType.USER_DEFINED).setPrimary()
        listing.setComment(a, CodeUnit.PLATE_COMMENT, s.comment)

if write and changes:
    prog.save("apply symbols.toml", pyghidra.task_monitor())
prog.release(consumer)
print(f"{changes} change(s){'' if write else ' (dry run; --write to apply)'}")
