"""Rotas por PID: memória somente leitura, ponte Lua ou minimapa."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
import json
import math
import os
from pathlib import Path
import re
import subprocess
import struct
import time

from coleta import Cliente, Parar, Vigia, tamanho, xdo


BASE = Path(__file__).resolve().parent
STATUS = BASE / "estado.json"


def mapa(x, z):
    return 400 + math.trunc(x / 10), 550 + math.trunc(z / 10)


def memoria(pid):
    with open(f"/proc/{pid}/mem", "rb", buffering=0) as mem:
        cliente = Cliente(mem)
        x, _, z = cliente.ler(cliente.host + 0x3c, "3f")
        return mapa(x, z), cliente.estado()[0], len(cliente.nos())


def telemetria(log):
    try:
        arq = log.parent / "rota-pos.txt"
        if arq.is_symlink() or arq.stat().st_size > 128:
            return None
        hora, x, z, estado = arq.read_text().split()
        if 0 <= time.time() - int(hora) < 5:
            return mapa(float(x), float(z)), estado
    except (OSError, ValueError, OverflowError):
        pass
    return None


def janelas():
    try:
        ids = xdo("search", "--onlyvisible", "--class", "elementclient").split()
    except subprocess.CalledProcessError as erro:
        if erro.returncode == 1:
            return {}
        raise
    resultado = {}
    for janela in ids:
        try:
            pid = int(xdo("getwindowpid", janela))
            proc = Path("/proc") / str(pid)
            if not (proc / "comm").read_text().lower().startswith("elementclient"):
                continue
            w, h = tamanho(janela)
            if w < 640 or h < 480:
                continue
            inicio = (proc / "stat").read_text().rsplit(")", 1)[1].split()[19]
            chave = (pid, inicio)
            if chave not in resultado or w*h > resultado[chave][0]:
                resultado[chave] = (w*h, janela, w, (proc / "cwd").resolve(strict=True))
        except (OSError, ValueError, subprocess.SubprocessError):
            continue  # Janela fechada durante a enumeração.
    return resultado


def coordenadas(janela, largura):
    imagem = subprocess.check_output([
        "magick", "import", "-window", janela, "-crop", f"50x14+{largura-239}+29",
        "+repage", "png:-"
    ], timeout=3)
    leituras = []
    for limiar in ("54%", "60%"):
        dados = subprocess.check_output([
            "magick", "png:-", "-channel", "R", "-separate", "+channel",
            "-threshold", limiar, "-negate", "-bordercolor", "white",
            "-border", "4", "-resize", "800%", "png:-"
        ], input=imagem, timeout=2)
        texto = subprocess.check_output([
            "tesseract", "stdin", "stdout", "--psm", "7", "-c",
            "tessedit_char_whitelist=0123456789,"
        ], input=dados, timeout=3, env=dict(os.environ, OMP_THREAD_LIMIT="1")).strip()
        if not re.fullmatch(rb"\d{3},\d{3}", texto):
            return None
        leituras.append(tuple(map(int, texto.split(b","))))
    return leituras[0] if leituras[0] == leituras[1] else None


def dividir(pontos, posicoes):
    """Voltas por proximidade, um destino por conta em cada rodada."""
    livres = list(pontos)
    rotas = {k: [] for k in sorted(posicoes)}
    while livres and rotas:
        for k, trecho in rotas.items():
            origem = trecho[-1][:2] if trecho else posicoes[k]
            alvo = min(livres, key=lambda p: math.dist(origem, p[:2]))
            livres.remove(alvo)
            trecho.append(alvo)
            if not livres:
                break
    return rotas


@dataclass
class Conta:
    log: Path
    vigia: Vigia = field(init=False)
    motivo: str = ""
    pos: tuple = None
    trecho: list = field(default_factory=list)
    indice: int = 0
    chegou: int = 0
    voltas: int = 0
    fonte: str = ""
    acao: str = ""
    recursos: int = None
    ponte: bool = False

    def __post_init__(self):
        try:
            self.vigia = Vigia(self.log.open("rb"))
            self.vigia.verificar()
        except (OSError, Parar) as erro:
            self.motivo = str(erro)

    def fechar(self):
        if hasattr(self, "vigia"):
            self.vigia.arquivo.close()

    def observar(self, pid, info):
        self.pos = None
        self.fonte, self.acao, self.recursos = "", "", None
        api = telemetria(self.log)
        self.ponte = api is not None
        try:
            if not self.motivo:
                self.vigia.verificar()
            try:
                self.pos, self.acao, self.recursos = memoria(pid)
                self.fonte = "memória"
            except (OSError, Parar, struct.error, ValueError, OverflowError):
                if api:
                    self.pos, self.acao = api
                    self.fonte = "PlayerAPI"
                else:
                    self.pos = coordenadas(info[1], info[2])
                    self.fonte = "minimapa"
            if not self.motivo:
                self.vigia.verificar()
        except Parar as erro:
            self.motivo = str(erro)
        except (OSError, subprocess.SubprocessError):
            self.pos = None

    def atualizar(self, trecho):
        if trecho != self.trecho:
            self.indice = self.chegou = self.voltas = 0
            self.trecho = trecho
        if self.motivo or not self.pos or not trecho:
            self.chegou = 0
            return
        if self.pos != tuple(trecho[self.indice][:2]):
            self.chegou = 0
            return
        self.chegou += 1
        if self.chegou == 2:
            self.chegou = 0
            self.indice = (self.indice + 1) % len(trecho)
            if self.indice == 0:
                self.voltas += 1


class Monitor:
    def __init__(self, pontos, guiar=False):
        self.pontos = pontos
        self.guiar = guiar
        self.contas = {}
        self.rotas = {}

    def ciclo(self, pool):
        abertas = janelas()
        for k in self.contas.keys() - abertas.keys():
            self.contas.pop(k).fechar()
        trabalhos = []
        for k, info in abertas.items():
            if k not in self.contas:
                self.contas[k] = Conta(info[3] / "logs/EC.log")
            trabalhos.append(pool.submit(self.contas[k].observar, k[0], info))
        for tarefa in trabalhos:
            tarefa.result()
        disponiveis = {}
        estados = {}
        for k, conta in self.contas.items():
            if sum(c.log == conta.log for c in self.contas.values()) > 1:
                estados[k] = "Pasta compartilhada: separe os clientes"
            elif conta.motivo:
                estados[k] = conta.motivo
            elif not conta.pos:
                estados[k] = "Minimapa ilegível"
            elif min(math.dist(conta.pos, p[:2]) for p in self.pontos) > 20:
                estados[k] = "Fora da região"
            else:
                disponiveis[k] = conta.pos
        if disponiveis.keys() != self.rotas.keys():
            self.rotas = dividir(self.pontos, disponiveis)
        linhas = []
        for k, conta in sorted(self.contas.items()):
            trecho = self.rotas.get(k, [])
            conta.atualizar(trecho)
            proximo = trecho[conta.indice] if trecho else None
            guiando = False
            if self.guiar and conta.ponte and proximo and len(trecho) > 1:
                try:
                    arquivo = conta.log.parent / "rota-destino.txt"
                    tmp = arquivo.with_suffix(f".{os.getpid()}.tmp")
                    with tmp.open("x", encoding="ascii") as destino:
                        destino.write(f"{int(time.time())} {proximo[0]} {proximo[1]}\n")
                    tmp.replace(arquivo)
                    guiando = True
                except OSError as erro:
                    estados[k] = str(erro)
            linhas.append(dict(pid=k[0], janela=abertas[k][1], posicao=conta.pos,
                               fonte=conta.fonte, acao=conta.acao, recursos=conta.recursos,
                               destino_publicado=guiando,
                               estado=estados.get(k, "Em rota" if trecho else "Sem trecho"),
                               proximo=proximo, rota=trecho, voltas=conta.voltas,
                               log_compartilhado=sum(c.log == conta.log for c in self.contas.values()) > 1))
        return linhas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rota", type=Path, default=BASE / "floresta.json")
    parser.add_argument("--uma-vez", action="store_true")
    parser.add_argument("--guiar", action="store_true", help="publicar destinos para o painel com Rota marcada")
    parser.add_argument("--copiar", type=int, metavar="PID", help="copiar próximo destino do PID")
    args = parser.parse_args()
    if args.copiar:
        estado = json.loads(STATUS.read_text())
        if not 0 <= time.time() - estado["hora"] <= 10:
            parser.error("monitor desatualizado")
        for linha in estado["contas"]:
            if linha["pid"] == args.copiar and linha["proximo"]:
                x, y, _ = linha["proximo"]
                subprocess.run(["wl-copy", f"{x},{y}"], check=True)
                return
        parser.error("conta sem destino ativo")
    pontos = json.loads(args.rota.read_text(encoding="utf8"))
    if not pontos or not all(isinstance(p, list) and len(p) == 3 and
                             all(type(x) is int and 100 <= x <= 999 for x in p[:2])
                             and isinstance(p[2], str) for p in pontos):
        parser.error("rota esperada: [[x, y, nome], ...]")
    if len({tuple(p[:2]) for p in pontos}) != len(pontos):
        parser.error("agrupe materiais na mesma coordenada")
    monitor = Monitor(pontos, args.guiar and not args.uma_vez)
    anterior = None
    try:
        with ThreadPoolExecutor(max_workers=4) as pool:
            while True:
                linhas = monitor.ciclo(pool)
                dados = json.dumps(dict(hora=time.time(), contas=linhas), ensure_ascii=False)
                if not args.uma_vez:
                    tmp = STATUS.with_suffix(f".{os.getpid()}.tmp")
                    tmp.write_text(dados, encoding="utf8")
                    tmp.replace(STATUS)
                if linhas != anterior:
                    print(dados, flush=True)
                    anterior = linhas
                if args.uma_vez:
                    break
                time.sleep(2)
    except KeyboardInterrupt:
        pass
    finally:
        for conta in monitor.contas.values():
            conta.fechar()


if __name__ == "__main__":
    main()
