"""Shared pyghidra helpers. Paths come from scripts/re (JAVA_HOME, GHIDRA_INSTALL_DIR, TCG_RE_PROJ)."""
import os

import pyghidra

pyghidra.start()
from ghidra.app.decompiler import DecompInterface  # noqa: E402
from ghidra.util.task import ConsoleTaskMonitor  # noqa: E402


def openproj():
    path = os.environ["TCG_RE_PROJ"]
    names = [f[:-4] for f in os.listdir(path) if f.endswith(".gpr")]
    if not names:
        raise SystemExit(f"no Ghidra project in {path}: run scripts/re-setup")
    return pyghidra.open_project(path, names[0])


def _paths(proj):
    out = []

    def rec(f):
        out.extend(x.getPathname() for x in f.getFiles())
        for d in f.getFolders():
            rec(d)

    rec(proj.getProjectData().getRootFolder())
    return out


def listfiles(proj):
    for p in _paths(proj):
        print(p)


def getprog(proj):
    p, consumer = pyghidra.consume_program(proj, _paths(proj)[0])
    return p, consumer


def decomp(program, addr, timeout=180):
    iface = DecompInterface()
    iface.openProgram(program)
    a = program.getAddressFactory().getDefaultAddressSpace().getAddress(addr)
    fn = program.getFunctionManager().getFunctionContaining(a)
    if not fn:
        return "NO FUNCTION at %x" % addr
    res = iface.decompileFunction(fn, timeout, ConsoleTaskMonitor())
    return res.getDecompiledFunction().getC()
