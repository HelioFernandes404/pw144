"""Quick look at the original client without Ghidra (LIEF + Capstone).

  scripts/re re/pe.py dis 0x5cab40 [bytes=96]   disassemble at a VA
  scripts/re re/pe.py str "Configs\\Coord_data.txt"   VA of a string (ASCII or UTF-16)
  scripts/re re/pe.py sections
"""
import os
import sys

import capstone
import lief

exe = lief.PE.parse(os.environ.get("TCG_CLIENT_EXE", "The Classic PW 1.4.4/ELEMENTCLIENT.EXE"))
base = exe.optional_header.imagebase


def read(va, n):
    return bytes(exe.get_content_from_virtual_address(va - base, n))


def main(argv):
    cmd = argv[1] if len(argv) > 1 else "sections"
    if cmd == "sections":
        for s in exe.sections:
            print(f"{s.name:8} va={base + s.virtual_address:#010x} size={s.virtual_size:#x}")
    elif cmd == "dis":
        va = int(argv[2], 0)
        n = int(argv[3], 0) if len(argv) > 3 else 96
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        for i in md.disasm(read(va, n), va):
            print(f"{i.address:#010x}  {i.bytes.hex():20} {i.mnemonic} {i.op_str}")
    elif cmd == "str":
        needle = argv[2]
        for s in exe.sections:
            data = bytes(s.content)
            for enc in (needle.encode("latin-1"), needle.encode("utf-16-le")):
                at = data.find(enc)
                while at >= 0:
                    print(f"{base + s.virtual_address + at:#010x} {s.name} {'utf16' if len(enc) > len(needle) else 'ascii'}")
                    at = data.find(enc, at + 1)
    else:
        print(__doc__)


main(sys.argv)
