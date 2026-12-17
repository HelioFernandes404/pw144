#!/usr/bin/env python3
"""Lista viva de nós de recurso para a ponte Lua (logs/trilha.nos).

Lê a hash de matters do cliente (build 2457) em /proc/<pid>/mem e publica, 1x/s:

    <epoch>
    <chave> <tid> <Ore|Herb|Wood> <x> <y> <z> <nome>
    ...

As chaves dos nós mudam quando o servidor recria os recursos; por isso a ponte não pode
depender de IDs fixos.

Sem sudo: com kernel.yama.ptrace_scope=1 só um ANCESTRAL pode ler a memória. Este script
vira child-subreaper (prctl) e lança o cliente (argumentos após `--`); o Wine faz
double-fork e o cliente órfão é re-parentado para cá, não para o systemd.

    python3 nos.py --conta 1 -- ../scripts/autologin-cliente.sh --conta 1 \
        --area "The Classic PW" --role Heliox --escolher 379,710
"""
import argparse
import ctypes
import os
from pathlib import Path
import signal
import struct
import subprocess
import sys
import time

BASE = Path(__file__).resolve().parent
RAIZ = BASE.parent
KIND = {2861: "Wood", 2862: "Ore", 2863: "Ore", 2864: "Ore", 2865: "Herb"}
RECURSOS = {}
for linha in (BASE / "recursos.tsv").read_text(encoding="utf8").splitlines():
    tid, grupo, nome = linha.split("\t")
    if int(grupo) in KIND:
        RECURSOS[int(tid)] = (KIND[int(grupo)], nome)

PR_SET_CHILD_SUBREAPER = 36
VT_HOST, VT_MATTERS = 0xDEAEC0, 0xE22170


def subreaper():
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0) != 0:
        raise OSError(ctypes.get_errno(), "prctl(PR_SET_CHILD_SUBREAPER)")


def colher_zumbis():
    while True:
        try:
            pid, _ = os.waitpid(-1, os.WNOHANG)
        except ChildProcessError:
            return
        if pid == 0:
            return


def achar_cliente(cliente):
    marca = "\\" + cliente.name + "\\"
    for d in Path("/proc").iterdir():
        if not d.name.isdigit():
            continue
        try:
            if (d / "comm").read_text().strip() != "ELEMENTCLIENT.E":
                continue
            cmd = (d / "cmdline").read_bytes().replace(b"\0", b" ").decode("utf8", "replace")
        except OSError:
            continue
        if marca in cmd:
            return int(d.name)
    return None


class Mem:
    def __init__(self, pid):
        self.fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)

    def close(self):
        os.close(self.fd)

    def ler(self, endereco, formato):
        fmt = struct.Struct("<" + formato)
        dados = os.pread(self.fd, fmt.size, endereco)
        if len(dados) != fmt.size:
            raise OSError("leitura curta")
        return fmt.unpack(dados)

    def u(self, endereco):
        return self.ler(endereco, "I")[0]


def varrer(m):
    """Nós de coleta vivos: [(chave, tid, x, y, z)], ou None fora do mundo."""
    game = m.u(0x10A7BCC)
    p = m.u(game + 0x1C)
    host, world = m.u(p + 0x28), m.u(p + 0x14)
    if not host or not world or m.u(host) != VT_HOST:
        return None
    man = m.u(world + 0x24)
    if not man or m.u(man) != VT_MATTERS:
        return None
    vetor, n = m.u(man + 0x1C), m.u(man + 0x28)
    if not 1 <= n <= 4096:
        return None
    nos, vistos = [], set()
    for ptr in m.ler(vetor, f"{n}I"):
        while ptr:
            if ptr in vistos or len(vistos) >= 8192:
                return None  # tabela mudando no meio da leitura
            vistos.add(ptr)
            ptr, obj, chave = m.ler(ptr, "3I")
            if not obj or m.u(obj + 0xB4) != 8:
                continue
            ident, tid = m.ler(obj + 0x110, "2I")
            if ident != chave or tid not in RECURSOS or m.ler(obj + 0x150, "B")[0] != 2:
                continue
            nos.append((chave, tid, *m.ler(obj + 0x3C, "3f")))
    return nos


def gravar(logs, agora, nos):
    tmp = logs / "trilha.nos.tmp"
    with open(tmp, "w", encoding="utf8") as f:
        f.write(f"{agora}\n")
        for chave, tid, x, y, z in nos:
            kind, nome = RECURSOS[tid]
            f.write(f"{chave} {tid} {kind} {x:.2f} {y:.2f} {z:.2f} {nome}\n")
    os.replace(tmp, logs / "trilha.nos")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--conta", type=int, default=1)
    ap.add_argument("--intervalo", type=float, default=1.0)
    ap.add_argument("lancar", nargs=argparse.REMAINDER, help="-- comando que abre o cliente")
    a = ap.parse_args()
    cliente = RAIZ / "build" / f"cliente-rota-{a.conta}"
    logs = cliente / "logs"
    if not logs.is_dir():
        sys.exit(f"logs não encontrados: {logs}")
    cmd = a.lancar[1:] if a.lancar[:1] == ["--"] else a.lancar

    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    subreaper()
    if cmd:
        subprocess.Popen(cmd)

    pid, mem, aviso, sumiu = None, None, "", None

    def dizer(texto):
        nonlocal aviso
        if texto != aviso:
            aviso = texto
            print(time.strftime("%H:%M:%S"), texto, flush=True)

    while True:
        colher_zumbis()
        if pid and not Path(f"/proc/{pid}").exists():
            dizer(f"cliente {pid} encerrou")
            if mem:
                mem.close()
            pid, mem, sumiu = None, None, time.monotonic()
        if not pid:
            pid = achar_cliente(cliente)
            if not pid:
                if sumiu and time.monotonic() - sumiu > 180:
                    dizer("sem cliente há 3 min; saindo")
                    return
                dizer("aguardando cliente")
                time.sleep(2)
                continue
            try:
                mem = Mem(pid)
            except PermissionError:
                sys.exit(f"sem permissão em /proc/{pid}/mem: lance o cliente por este script "
                         "(após --) ou use ptrace_scope=0 com autorização")
        try:
            nos = varrer(mem)
        except (OSError, struct.error):
            nos = None
        if nos is None:
            dizer("fora do mundo / tabela instável")
        else:
            gravar(logs, int(time.time()), nos)
            dizer(f"publicando nós (pid {pid})")
        time.sleep(a.intervalo)


if __name__ == "__main__":
    main()
