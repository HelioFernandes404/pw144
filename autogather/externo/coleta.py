"""Coleta externa para The Classic PW 1.4.4 (Wine, cliente 2457)."""
import argparse
import math
import os
from pathlib import Path
import struct
import subprocess
import time
from typing import NamedTuple


BASE = Path(__file__).resolve().parent
LOG = BASE.parents[1] / "The Classic PW 1.4.4/logs/EC.log"
RECURSOS = {}
for linha in (BASE / "recursos.tsv").read_text(encoding="utf8").splitlines():
    tid, grupo, nome = linha.split("\t")
    RECURSOS[int(tid)] = (int(grupo), nome)


class Parar(Exception):
    pass


class Vigia:
    marca = b"tc144 captchamina:"

    def __init__(self, arquivo):
        self.arquivo = arquivo
        self.anterior = b""
        self.bloqueado = False

    def verificar(self):
        f = self.arquivo
        st = os.stat(f.name)
        if not os.path.samestat(st, os.fstat(f.fileno())) or st.st_size < f.tell():
            raise Parar("EC.log substituído ou truncado")
        dados = self.anterior + f.read().lower()
        self.anterior = dados[-(len(self.marca) - 1):]
        if self.bloqueado or self.marca in dados:
            self.bloqueado = True
            raise Parar("CaptchaMina no EC.log. Verifique o jogo manualmente.")


class No(NamedTuple):
    chave: int
    tid: int
    pos: tuple


def projetar(pos, matriz, largura, altura):
    x, y, z = pos
    cx, cy, cz, w = (
        x * matriz[i] + y * matriz[i+4] + z * matriz[i+8] + matriz[i+12]
        for i in range(4)
    )
    if not (w > 0 and 0 <= cz <= w and abs(cx) < w and abs(cy) < w):
        return None
    sx, sy = (1 + cx/w)/2, (1 - cy/w)/2
    # Evita minimapa, missões, chat e barras de ação.
    if .08 < sx < .79 and .21 < sy < .85 and not (sx < .24 and sy > .63):
        return round(sx * largura), round(sy * altura)


class Cliente:
    def __init__(self, mem):
        self.fd = mem.fileno()
        game = self.u(0x10a7bcc)
        self.p = self.u(game + 0x1c)
        self.host = self.u(self.p + 0x28)
        self.world = self.u(self.p + 0x14)
        self.cam = self.u(self.u(game + 4) + 0xac)
        self.man = self.u(self.world + 0x24)
        self.am = self.u(self.host + 0x13f8)
        if (self.u(self.host), self.u(self.cam), self.u(self.man), self.u(self.am)) != (
            0xdeaec0, 0xe89b04, 0xe22170, 0xdeb1b0
        ):
            raise Parar("cliente incompatível ou personagem fora do mundo")

    def ler(self, endereco, formato):
        fmt = struct.Struct("<" + formato)
        return fmt.unpack(os.pread(self.fd, fmt.size, endereco))

    def u(self, endereco):
        return self.ler(endereco, "I")[0]

    def estado(self):
        if self.u(self.p+0x28) != self.host or self.u(self.p+0x14) != self.world:
            raise Parar("personagem ou mundo mudou")
        grupo = self.u(self.am + 0x38)
        if grupo > 2:
            raise Parar("grupo de ações inválido")
        vetor, _, _, n = self.ler(self.am + 8 + grupo*16, "4I")
        if not 1 <= n <= 64:
            raise Parar("lista de ações inválida")
        estado = "parado"
        for obj in self.ler(vetor, f"{n}I"):
            acao = self.u(obj + 4)
            if acao == 11 and self.ler(obj + 0x28, "B")[0]:
                return "coletando", self.u(obj + 0x2c)
            if acao:
                estado = "andando" if acao == 2 else "ocupado"
        return estado, None

    def nos(self):
        vetor = self.u(self.man + 0x1c)
        n = self.u(self.man + 0x28)
        if not 1 <= n <= 4096:
            raise Parar("tabela de objetos inválida")
        vistos = set()
        resultado = {}
        for ptr in self.ler(vetor, f"{n}I"):
            while ptr:
                if ptr in vistos or len(vistos) >= 8192:
                    raise Parar("tabela de objetos instável")
                vistos.add(ptr)
                ptr, obj, chave = self.ler(ptr, "3I")
                if not obj or self.u(obj+0xb4) != 8:
                    continue
                ident, tid = self.ler(obj+0x110, "2I")
                if ident == chave and tid in RECURSOS and self.ler(obj+0x150, "B") == (2,):
                    resultado[chave] = No(chave, tid, self.ler(obj+0x3c, "3f"))
        return resultado

    def candidatos(self, tamanho, raio, filtro):
        hp = self.ler(self.host+0x3c, "3f")
        vp = self.ler(self.cam+0xe8, "16f")
        opcoes = []
        for no in self.nos().values():
            grupo, _ = RECURSOS[no.tid]
            if no.tid not in filtro if filtro else not 2861 <= grupo <= 2865:
                continue
            d = math.dist(hp, no.pos)
            x, y, z = no.pos
            alvo = (x, y + (.55 if no.tid == 3536 else .35), z)
            ponto = projetar(alvo, vp, *tamanho)
            if d <= raio and ponto:
                opcoes.append((d, no, ponto))
        return sorted(opcoes)


def xdo(*args):
    return subprocess.check_output(["xdotool", *map(str, args)], text=True, timeout=2).strip()


def tamanho(janela):
    geo = dict(l.split("=") for l in xdo("getwindowgeometry", "--shell", janela).splitlines())
    return int(geo["WIDTH"]), int(geo["HEIGHT"])


def aguardar(cliente, no, vigia):
    inicio = time.monotonic()
    coletando = False
    anterior = None
    while time.monotonic() - inicio < 25:
        vigia.verificar()
        estado, tid = cliente.estado()
        if estado != anterior:
            print(estado, flush=True)
            anterior = estado
        if estado == "ocupado" or (tid is not None and tid != no.tid):
            raise Parar("ação inesperada")
        coletando |= estado == "coletando"
        if cliente.nos().get(no.chave) != no:
            if not coletando:
                raise Parar("alvo sumiu sem coleta observada")
            # O desafio pode aparecer no mesmo instante em que o nó some.
            for _ in range(20):
                time.sleep(.05)
                vigia.verificar()
            if cliente.estado()[0] != "parado":
                raise Parar("personagem ainda em ação")
            print("Coleta observada; nó removido.", flush=True)
            return
        if not coletando and time.monotonic() - inicio > 6:
            raise Parar("coleta não iniciou; confira o terreno e a câmera")
        time.sleep(.08)
    raise Parar("tempo de coleta excedido")


def executar(args):
    janelas = xdo("search", "--onlyvisible", "--class", "elementclient").split()
    if len(janelas) != 1:
        raise Parar("esperada uma janela do jogo")
    janela = janelas[0]
    pid = int(xdo("getwindowpid", janela))
    if not Path(f"/proc/{pid}/comm").read_text().lower().startswith("elementclient"):
        raise Parar("processo inesperado")
    with LOG.open("rb") as log, open(f"/proc/{pid}/mem", "rb", buffering=0) as mem:
        vigia = Vigia(log)
        vigia.verificar()
        cliente = Cliente(mem)
        if args.executar:
            print("Foque o jogo em 4 segundos. Ctrl+C interrompe.", flush=True)
            time.sleep(4)
        for _ in range(args.limite):
            vigia.verificar()
            tela = tamanho(janela)
            opcoes = cliente.candidatos(tela, args.raio, args.tid)
            if not opcoes:
                print("Sem alvo projetado no raio.")
                return
            for d, no, ponto in opcoes[:1] if args.executar else opcoes:
                print(f"{no.tid} {RECURSOS[no.tid][1]} {d:.1f} m → {ponto}", flush=True)
            if not args.executar:
                return

            def conferir():
                if xdo("getwindowfocus") != janela or tamanho(janela) != tela:
                    raise Parar("foco ou tamanho mudou")
                atuais = cliente.candidatos(tela, args.raio, args.tid)
                if not atuais or atuais[0][1:] != (no, ponto) or cliente.estado()[0] != "parado":
                    raise Parar("alvo, câmera ou ação mudou")
                vigia.verificar()

            conferir()
            xdo("mousemove", "--window", janela, *ponto)
            time.sleep(.15)
            mouse = dict(l.split("=") for l in xdo("getmouselocation", "--shell").splitlines())
            if mouse["WINDOW"] != janela:
                raise Parar("cursor fora do jogo")
            conferir()
            xdo("click", 1)
            aguardar(cliente, no, vigia)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executar", action="store_true", help="enviar cliques (padrão: apenas listar)")
    parser.add_argument("--limite", type=int, default=1, help="máximo de tentativas")
    parser.add_argument("--raio", type=float, default=15, help="distância máxima em metros")
    parser.add_argument("--tid", type=int, action="append", help="filtrar recurso; repetível")
    args = parser.parse_args()
    if args.limite < 1 or not 0 < args.raio <= 100:
        parser.error("limite positivo e raio entre 0 e 100 m")
    try:
        executar(args)
    except (Parar, OSError, struct.error, subprocess.SubprocessError) as erro:
        raise SystemExit(f"Parado: {erro}")
    except KeyboardInterrupt:
        raise SystemExit("Interrompido.")
