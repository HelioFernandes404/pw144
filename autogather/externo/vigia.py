#!/usr/bin/env python3
"""Vigia 24h: mantém cliente, nos.py, CaptchaMina e trilha rodando; reconecta sempre.

Cenários (decisão é sempre voltar ao jogo):
  1. reinício programado do servidor  -> link cai; relogin falha até o servidor voltar
  2. queda do servidor / da conexão    -> idem
Detecção (white-box, sem tela): EC.log com `OnLinkBroken`/`EVENT_DISCONNECT`, cliente
fechado/crash, ou ponte Lua parada (captchamina.estado sem atualizar).
Reação: fecha o cliente e reloga via nos.py + autologin; se não entrar no mundo,
tenta de novo com backoff 1, 2, 5, 10 min (teto 10) para sempre.

    python3 vigia.py --conta 1 --role Heliox
"""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import time

BASE = Path(__file__).resolve().parent
RAIZ = BASE.parent
QUEDA = (b"OnLinkBroken", b"EVENT_DISCONNECT")
NO_MUNDO = (b"SetServerTime", b"iCheckID=1")
BACKOFF = [60, 120, 300, 600]
ROTA = "2335,-3060 2400,-3048 2410,-3088 2408,-3111 2344,-3131 2330,-3122 2341,-2984 2330,-2981"


def log(logs, texto):
    linha = time.strftime("%H:%M:%S ") + texto
    print(linha, flush=True)
    with open(logs / "vigia.log", "a", encoding="utf8") as f:
        f.write(linha + "\n")


def notificar(titulo, corpo):
    try:
        subprocess.run(["notify-send", "-a", "Vigia", titulo, corpo], timeout=3)
    except (OSError, subprocess.SubprocessError):
        pass


def pids(padrao):
    r = subprocess.run(["pgrep", "-f", padrao], capture_output=True, text=True)
    return [int(p) for p in r.stdout.split() if int(p) != os.getpid()]


def ec(logs):
    try:
        return (logs / "EC.log").read_bytes()
    except OSError:
        return b""


def estado_ponte(logs):
    """Segundos desde a última escrita da ponte Lua (captchamina.estado)."""
    try:
        return time.time() - (logs / "captchamina.estado").stat().st_mtime
    except OSError:
        return 1e9


def fechar_cliente():
    for padrao in ("nos.py --conta", "start.exe /exec ELEMENTCLIENT"):
        for p in pids(padrao):
            os.kill(p, signal.SIGTERM)
    for p in pids("ELEMENTCLIENT.EXE"):
        os.kill(p, signal.SIGTERM)
    for _ in range(20):
        if not subprocess.run(["pgrep", "-x", "ELEMENTCLIENT.E"], capture_output=True).stdout:
            return
        time.sleep(1)
    subprocess.run(["pkill", "-9", "-x", "ELEMENTCLIENT.E"])


def clicar_escolher(xy):
    """Clique em Escolher na lista de servidores (mesmo passo do autologin-cliente.sh)."""
    try:
        w = subprocess.run(["xdotool", "search", "--onlyvisible", "--class", "elementclient"],
                           capture_output=True, text=True, timeout=3).stdout.split()
        if w:
            x, y = xy.split(",")
            subprocess.run(["xdotool", "mousemove", "--window", w[0], x, y, "sleep", "0.3", "click", "1"],
                           timeout=5)
    except (OSError, subprocess.SubprocessError):
        pass


def logar(a, logs):
    """Abre o cliente via nos.py (subreaper) e espera o mundo. True se entrou."""
    fechar_cliente()
    saida = open(logs / "nos.out", "a")
    subprocess.Popen(
        ["python3", str(BASE / "nos.py"), "--conta", str(a.conta), "--",
         str(RAIZ / "scripts/autologin-cliente.sh"), "--conta", str(a.conta),
         "--area", a.area, "--role", a.role, "--escolher", a.escolher],
        cwd=BASE, stdout=saida, stderr=subprocess.STDOUT, start_new_session=True)
    inicio = time.monotonic()
    while time.monotonic() - inicio < 240:
        time.sleep(5)
        dados = ec(logs)
        if any(m in dados for m in NO_MUNDO) and not any(m in dados for m in QUEDA):
            return True
        decorrido = time.monotonic() - inicio
        if 40 <= decorrido and int(decorrido) % 30 < 5:
            clicar_escolher(a.escolher)  # autologin às vezes clica cedo demais
    return False


def garantir_daemons(a, logs):
    if not pids(f"captchamina.py --conta {a.conta}"):
        py = BASE / ".venv/bin/python"
        subprocess.Popen([str(py), "captchamina.py", "--conta", str(a.conta), "--modelo", a.modelo],
                         cwd=BASE, stdout=open(logs / "captchamina.out", "a"),
                         stderr=subprocess.STDOUT, start_new_session=True)
        log(logs, "CaptchaMina (re)iniciado")


def comandar_trilha(a, logs):
    """Equivale ao loop bash: reemite a trilha 1x/s, exceto com o desafio aberto."""
    try:
        vis = (logs / "captchamina.estado").read_text().split()[1]
    except (OSError, IndexError):
        vis = "0"
    if vis == "1":
        return
    agora = int(time.time())
    tmp = logs / "trilha.cmd.tmp"
    tmp.write_text(f"{agora} {agora} {a.raio} 111 {ROTA}")
    os.replace(tmp, logs / "trilha.cmd")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--conta", type=int, default=1)
    ap.add_argument("--area", default="The Classic PW")
    ap.add_argument("--role", required=True)
    ap.add_argument("--escolher", default="379,716")
    ap.add_argument("--modelo", default="opus")
    ap.add_argument("--raio", type=int, default=30)
    ap.add_argument("--horas", type=float, default=24)
    a = ap.parse_args()
    logs = RAIZ / "build" / f"cliente-rota-{a.conta}" / "logs"
    fim = time.monotonic() + a.horas * 3600
    signal.signal(signal.SIGTERM, lambda *_: os._exit(0))

    log(logs, f"vigia iniciado ({a.horas:g} h)")
    tentativas, proxima, motivo = 0, 0.0, None
    cliente_ok = bool(subprocess.run(["pgrep", "-x", "ELEMENTCLIENT.E"], capture_output=True).stdout)
    if not cliente_ok:
        motivo = "cliente fechado"
    while time.monotonic() < fim:
        garantir_daemons(a, logs)
        if motivo is None:
            dados = ec(logs)
            if not subprocess.run(["pgrep", "-x", "ELEMENTCLIENT.E"], capture_output=True).stdout:
                motivo = "cliente fechado/crash"
            elif any(m in dados for m in QUEDA):
                motivo = "conexão caiu (OnLinkBroken/EVENT_DISCONNECT)"
            elif estado_ponte(logs) > 120:
                motivo = "ponte Lua parada há >2 min"
            if motivo:
                log(logs, f"QUEDA: {motivo}")
                notificar("Vigia: caiu", motivo)
        if motivo:
            if time.monotonic() < proxima:
                time.sleep(5)
                continue
            tentativas += 1
            log(logs, f"relogin tentativa {tentativas}")
            if logar(a, logs):
                log(logs, "de volta ao mundo")
                notificar("Vigia: reconectado", f"após {tentativas} tentativa(s)")
                tentativas, motivo = 0, None
                time.sleep(15)  # ponte Lua carregar
            else:
                espera = BACKOFF[min(tentativas - 1, len(BACKOFF) - 1)]
                log(logs, f"não entrou (servidor fora?); nova tentativa em {espera // 60} min")
                fechar_cliente()
                proxima = time.monotonic() + espera
            continue
        comandar_trilha(a, logs)
        time.sleep(1)
    log(logs, "vigia encerrado (tempo esgotado)")


if __name__ == "__main__":
    main()
