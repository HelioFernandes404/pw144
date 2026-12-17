#!/usr/bin/env python3
"""CaptchaMina: leitura do desafio (Claude Agent SDK) e resposta via função do client.

Fluxo:
  1. A ponte Lua (autogather.lua) publica:
       logs/captchamina.estado  -> "<epoch> <visivel> <bloqueado>"
       logs/captchamina.teclado -> "0=Q 1=W ..." (rótulo de cada Btn_TeclaNN via DlgApi)
       logs/captchamina.geom    -> retângulos crus de cada botão (DlgApi.GetItemRect/GetItemText)
  2. Este app detecta o desafio, captura a janela, lê o código com o Agent SDK e escreve
     logs/captchamina.resposta; o Lua executa DlgApi.SetItemText(DEFAULT_Edt_Resposta) e
     DlgApi.OnCommand("confirmar"). Sem clique/mouse/teclado sintético.

O token OAuth vem de CLAUDE_CODE_OAUTH_TOKEN/CAPTCHAMINA_OAUTH_TOKEN ou de
~/.claude/.credentials.json; nunca é gravado em arquivo nem em log.
"""
import argparse
import asyncio
import base64
import json
import os
import random
import re
import subprocess
import time
from pathlib import Path

BASE = Path(__file__).resolve().parent
AUTOGATHER = BASE.parent
FONTE = "/usr/share/fonts/Adwaita/AdwaitaMono-Bold.ttf"
TECLAS_XML = list("1234567890") + list("QWERTYUIOP") + list("ASDFGHJKL") + list("ZXCVBNM")
LINHAS_TAM = (10, 10, 9, 7)
# Centros dos Btn_Tecla00..35 no espaço lógico do diálogo (320x340, conforme o XML).
_POS = (
    [(60 + 20 * i, 224) for i in range(10)]
    + [(68 + 20 * i, 245) for i in range(10)]
    + [(77 + 20 * i, 265) for i in range(9)]
    + [(87 + 20 * i, 285) for i in range(7)]
)
BOTOES = {"confirmar": (102, 322), "trocar": (218, 322), "apagar": (247, 285)}


def logs_da_conta(conta):
    return AUTOGATHER / "build" / f"cliente-rota-{conta}" / "logs"


def token_oauth():
    for nome in ("CAPTCHAMINA_OAUTH_TOKEN", "CLAUDE_CODE_OAUTH_TOKEN"):
        valor = os.environ.get(nome, "").strip()
        if valor:
            return valor
    arquivo = Path.home() / ".claude/.credentials.json"
    try:
        dados = json.loads(arquivo.read_text(encoding="utf8"))
        token = dados["claudeAiOauth"]["accessToken"].strip()
        if not token:
            raise ValueError("vazio")
        return token
    except (OSError, KeyError, ValueError, json.JSONDecodeError) as erro:
        raise RuntimeError(f"token OAuth indisponível ({type(erro).__name__})")


def log_arquivo(logs, texto):
    try:
        logs.mkdir(parents=True, exist_ok=True)
        with (logs / "captchamina.log").open("a", encoding="utf8") as f:
            f.write(time.strftime("%H:%M:%S ") + texto + "\n")
    except OSError:
        pass


# ---------------------------------------------------------------------------
# Claude Agent SDK (visão)


async def consultar_claude(cap_png, tec_png, modelo="opus"):
    from claude_agent_sdk import (
        AssistantMessage,
        ClaudeAgentOptions,
        ResultMessage,
        TextBlock,
        query,
    )

    token = token_oauth()
    cap_b64 = base64.b64encode(cap_png.read_bytes()).decode()
    conteudo = [{"type": "text", "text": ""}]
    if tec_png is not None:
        tec_b64 = base64.b64encode(tec_png.read_bytes()).decode()
        instrucao = (
            "Imagem 1 é um recorte de texto (letras e números) de uma janela do jogo do próprio usuário. "
            "Imagem 2 é o teclado virtual da mesma janela, com as teclas embaralhadas; "
            "leia cada linha de cima para baixo e da esquerda para a direita. "
            "O teclado contém exatamente os 36 caracteres 0-9 e A-Z, cada um uma única vez; "
            "atenção para não repetir nem trocar letras parecidas (I/1, O/0, S/5, B/8, Z/2). "
            "Responda SOMENTE com JSON válido no formato "
            '{"texto":"CODIGO","linhas":["linha1","linha2","linha3","linha4"]}. '
            "texto = caracteres da imagem 1 em maiúsculas, sem espaços. "
            "linhas = as 4 linhas de teclas da imagem 2, respectivamente com 10, 10, 9 e 7 caracteres, "
            "sem espaços. Não explique nada."
        )
        conteudo = [
            {"type": "text", "text": instrucao},
            {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": cap_b64}},
            {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": tec_b64}},
        ]
    else:
        instrucao = (
            "Transcreva o texto (letras e números) desta imagem, recorte de uma janela do jogo do próprio usuário. "
            "Responda SOMENTE com JSON válido no formato {\"texto\":\"CODIGO\"}. "
            "texto = caracteres em maiúsculas, sem espaços. Não explique nada."
        )
        conteudo = [
            {"type": "text", "text": instrucao},
            {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": cap_b64}},
        ]

    async def stream():
        yield {"type": "user", "message": {"role": "user", "content": conteudo}}

    opcoes = ClaudeAgentOptions(
        env={"CLAUDE_CODE_OAUTH_TOKEN": token},
        tools=[],
        setting_sources=[],
        max_turns=1,
        system_prompt="Você transcreve textos de imagens e teclados virtuais com precisão. Só devolve JSON.",
        model=modelo,
    )
    resposta = ""
    async for mensagem in query(prompt=stream(), options=opcoes):
        if isinstance(mensagem, AssistantMessage):
            for bloco in mensagem.content:
                if isinstance(bloco, TextBlock):
                    resposta = bloco.text
        elif isinstance(mensagem, ResultMessage):
            if mensagem.result:
                resposta = mensagem.result
            if mensagem.is_error:
                raise RuntimeError(f"Agent SDK: {mensagem.subtype}")
    return resposta


def extrair_json(texto):
    texto = str(texto).strip()
    if texto.startswith("```"):
        texto = re.sub(r"^```[a-zA-Z]*\s*", "", texto)
        texto = re.sub(r"\s*```$", "", texto)
    decodificador = json.JSONDecoder()
    for i, char in enumerate(texto):
        if char != "{":
            continue
        try:
            objeto, _ = decodificador.raw_decode(texto[i:])
            if isinstance(objeto, dict):
                return objeto
        except json.JSONDecodeError:
            continue
    # Fallback: o modelo às vezes responde só o código (ex.: "MA32N"), sem JSON.
    codigo = re.fullmatch(r"[\s\"'`]*([A-Za-z0-9]{3,10})[\s\"'`.]*", texto)
    if codigo:
        return {"texto": codigo.group(1)}
    raise json.JSONDecodeError(f"nenhum objeto JSON encontrado (resposta {texto[:80]!r})", texto, 0)


def normalizar_texto(texto):
    return re.sub(r"[^A-Z0-9]", "", str(texto).upper())


def validar_linhas(linhas):
    if not isinstance(linhas, list) or len(linhas) != 4:
        raise ValueError("teclado com linhas inválidas")
    limpas = []
    for linha, tam in zip(linhas, LINHAS_TAM):
        s = re.sub(r"[^A-Z0-9]", "", str(linha).upper())
        if len(s) != tam:
            raise ValueError(f"linha do teclado com {len(s)} caracteres (esperado {tam})")
        limpas.append(s)
    return limpas, "".join(limpas)


def teclado_do_lua(logs):
    """Rótulos dos botões lidos pelo Lua via DlgApi.GetItemText."""
    try:
        caminho = logs / "captchamina.teclado"
        if time.time() - caminho.stat().st_mtime > 3:
            return None
        dados = caminho.read_text(encoding="utf8").strip().split()
        if len(dados) != 36:
            return None
        letras = []
        for i, par in enumerate(dados):
            idx, char = par.split("=", 1)
            if int(idx) != i or len(normalizar_texto(char)) != 1:
                return None
            letras.append(normalizar_texto(char))
        return letras
    except (OSError, ValueError):
        return None


# ---------------------------------------------------------------------------
# Captura, geometria e cliques


def capturar_janela(saida):
    erro = None
    for _ in range(3):
        try:
            clientes = subprocess.check_output(["hyprctl", "clients", "-j"], text=True, timeout=3)
            lista = json.loads(clientes)
            cand = [
                c for c in lista
                if re.search("elementclient", str(c.get("class", "")), re.I)
                and c.get("mapped") and not c.get("hidden")
            ]
            if not cand:
                raise RuntimeError("janela do jogo não encontrada")
            janela = max(cand, key=lambda c: c["size"][0] * c["size"][1])
            ativa = json.loads(subprocess.check_output(["hyprctl", "activewindow", "-j"], text=True, timeout=3))
            if ativa.get("class") != "elementclient.exe":
                subprocess.run(
                    ["hyprctl", "dispatch", 'hl.dsp.focus({ window = "class:^(elementclient.exe)$" })'],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3,
                )
                time.sleep(0.35)
            x, y = janela["at"]
            w, h = janela["size"]
            subprocess.run(["grim", "-g", f"{x},{y} {w}x{h}", str(saida)], check=True, timeout=5)
            if saida.exists() and saida.stat().st_size > 0:
                return
            raise RuntimeError("captura vazia")
        except (OSError, subprocess.SubprocessError, json.JSONDecodeError, RuntimeError) as ex:
            erro = ex
            time.sleep(0.5)
    raise RuntimeError(f"falha ao capturar a janela: {erro}")


def rect_dialogo(largura, altura, override=None):
    if override:
        partes = [int(x) for x in re.split(r"[,x ]+", override.strip()) if x]
        if len(partes) != 4:
            raise ValueError("--dialogo espera x,y,w,h")
        return tuple(partes)
    dw = largura * 320.0 / 1280.0
    dh = altura * 340.0 / 800.0
    return ((largura - dw) / 2.0, (altura - dh) / 2.0, dw, dh)


def recortar(img, rect, fx, fy, fw, fh, escala, saida):
    from PIL import Image

    dx, dy, dw, dh = rect
    caixa = (
        max(0, int(round(dx + fx * dw))),
        max(0, int(round(dy + fy * dh))),
        min(img.width, int(round(dx + (fx + fw) * dw))),
        min(img.height, int(round(dy + (fy + fh) * dh))),
    )
    if caixa[2] <= caixa[0] or caixa[3] <= caixa[1]:
        raise RuntimeError("recorte do diálogo inválido")
    parte = img.crop(caixa)
    parte = parte.resize((parte.width * escala, parte.height * escala), Image.LANCZOS)
    parte.save(saida)
    return caixa


# ---------------------------------------------------------------------------
# Mapeamento de coordenadas


def centro_logico(indice):
    return _POS[indice]


def ponto_logico_em_janela(cx, cy, rect):
    dx, dy, dw, dh = rect
    return (dx + cx * dw / 320.0, dy + cy * dh / 340.0)


def ler_geom(logs):
    """Lê captchamina.geom -> (win, escala, itens). itens: nome -> (x,y,w,h,texto).

    Aceita o formato novo do Lua (`item NOME 1 x y w h [extras] TEXTO`) e extrai
    campos nomeados (`left/top/...` ou `x/y/width/height`) se os 4 primeiros vierem nil.
    """
    try:
        caminho = logs / "captchamina.geom"
        if time.time() - caminho.stat().st_mtime > 3:
            return None
        win = None
        escala = None
        itens = {}
        for linha in caminho.read_text(encoding="utf8").splitlines():
            partes = linha.split()
            if not partes:
                continue
            if partes[0] == "win" and len(partes) >= 6 and partes[1] == "1":
                win = tuple(float(x) for x in partes[2:6])
            elif partes[0] == "scale" and len(partes) >= 4 and partes[1] == "1":
                escala = tuple(float(x) for x in partes[2:4] if x and x != "nil")
            elif partes[0] == "item" and len(partes) >= 4 and partes[2] == "1":
                nome = partes[1]
                resto = partes[3:]
                nao_kv = [t for t in resto if "=" not in t]
                label = normalizar_texto(nao_kv[-1]) if nao_kv else ""
                nums = []
                for t in nao_kv:
                    if t == "nil":
                        continue
                    try:
                        nums.append(float(t))
                    except ValueError:
                        pass
                if len(nums) >= 4:
                    x, y, w, h = nums[0:4]
                    itens[nome] = (x, y, w, h, label)
                else:
                    extras = dict(t.split("=", 1) for t in resto if "=" in t)
                    def val(*chaves):
                        for k in chaves:
                            if k in extras:
                                try:
                                    return float(extras[k])
                                except ValueError:
                                    pass
                        return None
                    x = val("left", "x", "Left", "X")
                    y = val("top", "y", "Top", "Y")
                    if x is not None and y is not None:
                        w = val("width", "w", "Width") or 0.0
                        h = val("height", "h", "Height") or 0.0
                        if w == 0.0 or h == 0.0:
                            r = val("right", "x2", "Right", "bottom", "y2", "Bottom")
                        itens[nome] = (x, y, w, h, label)
        if not itens:
            return None
        return win, escala, itens
    except (OSError, ValueError):
        return None


def rect_via_geom(geom, largura, altura):
    """Deriva o retângulo do diálogo (320x340) a partir do geom do client."""
    if not geom:
        return None
    win, _escala, itens = geom
    item = itens.get("Btn_Tecla00")
    if not item:
        return None
    x, y, _w, _h, _t = item
    base_w = win[2] if (win and win[2]) else 1280.0
    base_h = win[3] if (win and win[3]) else 800.0
    relativo = x <= 340 and y <= 340
    if relativo:
        dx = (base_w - 320) / 2.0
        dy = (base_h - 340) / 2.0
    else:
        dx, dy = x - 50.0, y - 214.0  # Btn_Tecla00 no XML: (50,214)
    sx, sy = largura / base_w, altura / base_h
    return (dx * sx, dy * sy, 320.0 * sx, 340.0 * sy)


def cliques(indices, teclado, rect, geom, largura, altura, escale_logico=True):
    """Devolve a lista de pontos (px,py) na janela: teclas (sem Confirmar).

    Se geom estiver disponível, usa os retângulos crus do client; senão usa o layout
    XML sobre `rect`.
    """
    pontos = []
    if geom is not None:
        win, escala, itens = geom
        base_w = win[2] if (win and win[2]) else 1280.0
        base_h = win[3] if (win and win[3]) else 800.0
        xs = [v[0] for v in itens.values()]
        ys = [v[1] for v in itens.values()]
        relativo = bool(xs and ys and max(xs) <= 340 and max(ys) <= 340)
        for indice in indices:
            nome = f"Btn_Tecla{indice:02d}"
            if nome not in itens:
                raise RuntimeError(f"tecla {nome} ausente no geom")
            x, y, w, h, _ = itens[nome]
            if relativo:
                cx = rect[0] + (x + w / 2.0) * rect[2] / 320.0
                cy = rect[1] + (y + h / 2.0) * rect[3] / 340.0
            else:
                cx = (x + w / 2.0) * largura / base_w
                cy = (y + h / 2.0) * altura / base_h
            pontos.append((cx, cy))
        if "Btn_Confirmar" not in itens:
            raise RuntimeError("botão confirmar ausente no geom")
        return pontos
    for indice in indices:
        cx, cy = centro_logico(indice)
        pontos.append(ponto_logico_em_janela(cx, cy, rect))
    return pontos


def ponto_botao(nome, rect, geom, largura, altura):
    """Ponto do botão confirmar (ou trocar/apagar) na janela."""
    if geom is not None:
        win, escala, itens = geom
        base_w = win[2] if (win and win[2]) else 1280.0
        base_h = win[3] if (win and win[3]) else 800.0
        xs = [v[0] for v in itens.values()]
        ys = [v[1] for v in itens.values()]
        relativo = bool(xs and ys and max(xs) <= 340 and max(ys) <= 340)
        key = {"confirmar": "Btn_Confirmar", "trocar": "Btn_Trocar", "apagar": "Btn_Apagar"}[nome]
        if key in itens:
            x, y, w, h, _ = itens[key]
            if relativo:
                cx = rect[0] + (x + w / 2.0) * rect[2] / 320.0
                cy = rect[1] + (y + h / 2.0) * rect[3] / 340.0
            else:
                cx = (x + w / 2.0) * largura / base_w
                cy = (y + h / 2.0) * altura / base_h
            return (cx, cy)
    dx, dy, dw, dh = rect
    cx, cy = BOTOES[nome]
    return (dx + cx * dw / 320.0, dy + cy * dh / 340.0)


# ---------------------------------------------------------------------------
# Resolução


async def resolver_imagem(png, logs, rect_override=None, modelo="opus", tentativas=4):
    from PIL import Image

    img = Image.open(png).convert("RGB")
    rect = rect_dialogo(img.width, img.height, rect_override)
    cap = logs / "captchamina-cap.png"
    tec = logs / "captchamina-tec.png"
    recortar(img, rect, 32 / 320, 58 / 340, 256 / 320, 64 / 340, 3, cap)

    teclado = teclado_do_lua(logs)
    if teclado is None:
        recortar(img, rect, 36 / 320, 204 / 340, 248 / 320, 98 / 340, 6, tec)
    texto = None
    linhas = None
    ultimo_erro = None
    for i in range(tentativas):
        # Recusas/erros alternam de modelo (opus ↔ sonnet) para não repetir o mesmo bloqueio.
        usar = modelo if i % 2 == 0 else ("sonnet" if modelo == "opus" else "opus")
        try:
            bruto = await consultar_claude(cap, None if teclado else tec, usar)
            dados = extrair_json(bruto)
            texto = normalizar_texto(dados.get("texto", ""))
            if not (3 <= len(texto) <= 10):
                raise ValueError(f"texto inválido: {texto!r}")
            if teclado is None:
                linhas, mapa = validar_linhas(dados.get("linhas", []))
                teclado = list(mapa)
            if len(set(teclado)) != 36:
                raise ValueError("teclado com caracteres repetidos")
            indices = [teclado.index(c) for c in texto]
            return texto, teclado, indices, rect
        except Exception as erro:
            ultimo_erro = erro
            log_arquivo(logs, f"Leitura falhou: {type(erro).__name__}: {str(erro)[:160]}")
    raise RuntimeError(f"não foi possível ler o desafio: {ultimo_erro}")


def ler_rect_ec(logs):
    """Retângulo do diálogo a partir da linha do desafio no EC.log:
       "control ok 256x64 at (X,Y)" -> Img_Captcha (XML x=32,y=58) -> diálogo (X-32,Y-58,320,340)."""
    try:
        ec = logs / "EC.log"
        if not ec.exists():
            return None
        dados = ec.read_text(encoding="utf8", errors="ignore")
        ultimo = None
        for ultimo in re.finditer(r"control ok (\d+)x(\d+) at \((\d+),(\d+)\)", dados):
            pass
        if not ultimo:
            return None
        cx, cy = int(ultimo.group(3)), int(ultimo.group(4))
        return (cx - 32, cy - 58, 320, 340)
    except (OSError, ValueError):
        return None


def ler_estado(logs):
    try:
        st = (logs / "captchamina.estado").stat()
        if time.time() - st.st_mtime > 4:
            return None
        campos = (logs / "captchamina.estado").read_text(encoding="utf8").split()
        stamp, visivel, bloqueado = int(campos[0]), campos[1] == "1", campos[2] == "1"
        if abs(time.time() - stamp) > 4:
            return None
        return visivel, bloqueado
    except (OSError, ValueError, IndexError):
        return None


def captcha_aberto(logs):
    """Detecção automática (sem aviso do usuário) de que o CaptchaMina está aberto.

    Fonte principal: logs/captchamina.estado, escrito a cada segundo por
    autogather.lua com DlgApi.IsDialogShow("Win_TC144CaptchaMina").
    Usada como API reutilizável por features futuras; o daemon usa ler_estado().
    """
    estado = ler_estado(logs)
    return bool(estado and estado[0])


def salvar_evidencia(logs, rotulo):
    """Copia tela/recortes/geom/teclado com nome datado, para estudo entre desafios."""
    try:
        import shutil

        stamp = time.strftime("%Y%m%d-%H%M%S")
        for nome in ("captchamina-tela.png", "captchamina-cap.png", "captchamina-tec.png",
                     "captchamina.geom", "captchamina.teclado", "captchamina.cliques"):
            origem = logs / nome
            if origem.exists():
                shutil.copyfile(origem, logs / f"{rotulo}-{stamp}-{nome}")
    except OSError:
        pass


def notificar(titulo, corpo):
    try:
        subprocess.run(["notify-send", "-a", "CaptchaMina", "-t", "8000", titulo, corpo], timeout=3)
    except (OSError, subprocess.SubprocessError):
        pass


async def servir(args):
    logs = Path(args.logs).expanduser() if args.logs else logs_da_conta(args.conta)
    log_arquivo(logs, "CaptchaMina iniciado (SetItemText/OnCommand)" + (" [só registra]" if args.registrar else ""))
    ativo = False
    registrado = False
    avisou_desafio = False
    enviado_em = 0.0
    tentativa = 0
    desistiu = False
    erros = 0
    ultimo_aviso = 0.0
    while True:
        agora = time.time()
        estado = ler_estado(logs)
        if estado is None:
            if agora - ultimo_aviso > 30:
                ultimo_aviso = agora
                log_arquivo(logs, "Aguardando ponte Lua (estado ausente/desatualizado)")
            await asyncio.sleep(0.25)
            continue
        visivel, _bloqueado = estado
        if not visivel:
            if ativo:
                log_arquivo(logs, "Desafio fechado")
                if avisou_desafio and not desistiu:
                    notificar("CaptchaMina encerrado", "Desafio fechado.")
                ativo = False
                registrado = False
                avisou_desafio = False
                enviado_em = 0.0
                desistiu = False
            tentativa = 0
            erros = 0
            await asyncio.sleep(0.25)
            continue

        if not ativo:
            ativo = True
            tentativa = 0
            erros = 0
            registrado = False
            desistiu = False
            enviado_em = 0.0
            if not avisou_desafio:
                avisou_desafio = True
                notificar("CaptchaMina apareceu", "Desafio anti-bot detectado; resolvendo...")
            await asyncio.sleep(0.7)
            continue

        if registrado or desistiu:
            await asyncio.sleep(0.5)
            continue

        if enviado_em:
            decorrido = agora - enviado_em
            if decorrido < 3.0:
                await asyncio.sleep(0.2)
                continue
            log_arquivo(logs, f"SetItemText/OnCommand não fechou o desafio em {decorrido:.1f}s (tentativa {tentativa})")
            if tentativa >= args.max_tentativas:
                desistiu = True
                notificar("CaptchaMina falhou", "SetItemText/OnCommand não fechou o desafio.")
                log_arquivo(logs, "Desistindo após tentativas; aguardando fechar")
                enviado_em = 0.0
                await asyncio.sleep(0.5)
                continue
            enviado_em = 0.0
            log_arquivo(logs, "Tentando ler/enviar novamente via client")

        tentativa += 1
        png = logs / "captchamina-tela.png"
        try:
            fonte = os.environ.get("CAPTCHAMINA_SIM_FONTE")
            if fonte:
                png = Path(fonte)
            else:
                capturar_janela(png)
            from PIL import Image
            img = Image.open(png).convert("RGB")
            largura, altura = img.width, img.height

            rect_ec = ler_rect_ec(logs) if not fonte else None
            geom = ler_geom(logs) if not fonte else None
            rect_geom = rect_via_geom(geom, largura, altura) if geom else None
            geom_relativo = False
            if geom:
                xs = [v[0] for v in geom[2].values()]
                ys = [v[1] for v in geom[2].values()]
                geom_relativo = bool(xs and ys and max(xs) <= 340 and max(ys) <= 340)
            rect_fonte = (rect_ec or rect_geom) if geom_relativo else (rect_geom or rect_ec)
            rect_str = (
                f"{int(rect_fonte[0])},{int(rect_fonte[1])},{int(rect_fonte[2])},{int(rect_fonte[3])}"
                if rect_fonte else args.dialogo
            )
            inicio = time.time()
            texto, teclado, indices, rect = await resolver_imagem(
                png, logs, rect_str, args.modelo
            )
            if args.registrar:
                salvar_evidencia(logs, "real")
                registrado = True
                log_arquivo(
                    logs,
                    f"REGISTRADO em {time.time()-inicio:.1f}s: código={texto} "
                    f"(modo {'geom' if geom else 'layout'})",
                )
                notificar("CaptchaMina registrado", f"Código lido: {texto}")
            else:
                salvar_evidencia(logs, "real")
                resp_seq = int(time.time() * 1000) % 1000000000
                (logs / "captchamina.resposta").write_text(
                    f"{int(time.time())} {resp_seq} {texto}\n", encoding="utf8"
                )
                enviado_em = time.time()
                log_arquivo(
                    logs,
                    f"Resposta lida em {time.time()-inicio:.1f}s: {texto} -> SetItemText+OnCommand "
                    f"(modo {'geom' if geom else 'layout'}) (tentativa {tentativa})",
                )
                notificar("CaptchaMina resolvendo", f"Código: {texto} → SetItemText+OnCommand")
            erros = 0
        except Exception as erro:
            erros += 1
            log_arquivo(logs, f"Erro ao resolver: {type(erro).__name__}: {erro}")
            if erros >= 3:
                notificar("CaptchaMina erro", f"{type(erro).__name__}: {erro}")
                desistiu = True
        await asyncio.sleep(0.25)


# ---------------------------------------------------------------------------
# Simulação (imagem sintética + teclado embaralhado)


def gerar_simulacao(pasta, texto=None, largura=1600, altura=1000):
    from PIL import Image, ImageDraw, ImageFont

    random.seed()
    if texto is None:
        alfabeto = list("ABCDEFGHJKLMNPQRSTUVWXYZ23456789")
        texto = "".join(random.choice(alfabeto) for _ in range(5))
    pasta.mkdir(parents=True, exist_ok=True)
    img = Image.new("RGB", (largura, altura), (16, 38, 34))
    d = ImageDraw.Draw(img)
    rect = rect_dialogo(largura, altura)
    dx, dy, dw, dh = rect

    def esc(vx, vy):
        return int(round(dx + vx * dw / 320.0)), int(round(dy + vy * dh / 340.0))

    x0, y0 = esc(0, 0)
    x1, y1 = esc(320, 340)
    d.rectangle([x0, y0, x1, y1], fill=(24, 34, 52), outline=(92, 112, 138), width=2)
    f_titulo = ImageFont.truetype(FONTE, max(12, int(dh * 22 / 340)))
    f_texto = ImageFont.truetype(FONTE, max(9, int(dh * 14 / 340)))
    d.text(((x0 + x1) / 2, y0 + dh * 18 / 340), "Verificação anti-bot", fill=(255, 203, 74), font=f_titulo, anchor="mm")
    d.text(((x0 + x1) / 2, y0 + dh * 41 / 340), "Clique no teclado abaixo os caracteres da imagem.", fill=(255, 251, 202), font=f_texto, anchor="mm")

    cx, cy = esc(32, 58)
    cw, ch = esc(288, 58)[0] - cx, esc(32, 122)[1] - cy
    cap = Image.new("RGB", (cw, ch), (30, 44, 68))
    dc = ImageDraw.Draw(cap)
    for _ in range(90):
        px, py = random.randrange(cw), random.randrange(ch)
        dc.point((px, py), fill=tuple(random.randrange(90, 220) for _ in range(3)))
    for lin in range(5):
        dc.line([(random.randrange(cw), random.randrange(ch)), (random.randrange(cw), random.randrange(ch))],
                fill=(random.randrange(80, 180), random.randrange(120, 220), random.randrange(120, 230)), width=1)
    f_cap = ImageFont.truetype(FONTE, max(20, int(ch * 0.58)))
    passo = cw / (len(texto) + 1)
    for i, ch1 in enumerate(texto):
        box = int(f_cap.size * 1.2)
        gl = Image.new("RGBA", (box, box), (0, 0, 0, 0))
        dg = ImageDraw.Draw(gl)
        cor = (random.randrange(215, 256), random.randrange(215, 256), random.randrange(215, 256), 255)
        dg.text((box / 2, box / 2), ch1, fill=cor, font=f_cap, anchor="mm")
        ang = random.uniform(-14, 14)
        rot = gl.rotate(ang, resample=Image.BICUBIC, expand=True)
        cap.paste(rot, (int(passo * (i + 1) - rot.width / 2), int(ch / 2 - rot.height / 2 + random.randint(-2, 2))), rot)
    img.paste(cap, (cx, cy))
    d.rectangle([cx - 2, cy - 2, cx + cw + 1, cy + ch + 1], outline=(70, 88, 112), width=1)

    ex0, ey0 = esc(105, 136)
    ex1, ey1 = esc(215, 160)
    d.rectangle([ex0, ey0, ex1, ey1], fill=(18, 24, 34), outline=(90, 108, 132))
    d.text(((x0 + x1) / 2, y0 + dh * 172 / 340), "Tempo: 2:00        Tentativas: 3", fill=(200, 200, 200), font=f_texto, anchor="mm")

    letras = list(TECLAS_XML)
    random.shuffle(letras)
    pos = (
        [(50 + 20 * i, 214) for i in range(10)]
        + [(58 + 20 * i, 235) for i in range(10)]
        + [(67 + 20 * i, 255) for i in range(9)]
        + [(77 + 20 * i, 275) for i in range(7)]
    )
    for idx, (bx, by) in enumerate(pos):
        x0b, y0b = esc(bx, by)
        x1b, y1b = esc(bx + 20, by + 20)
        d.rectangle([x0b, y0b, x1b, y1b], fill=(56, 44, 30), outline=(140, 110, 66))
        f_tecla = ImageFont.truetype(FONTE, max(10, int((y1b - y0b) * 0.62)))
        d.text(((x0b + x1b) / 2, (y0b + y1b) / 2), letras[idx], fill=(255, 238, 181), font=f_tecla, anchor="mm")
    for (bx, by, bw) in ((52, 310, 100), (168, 310, 100)):
        x0b, y0b = esc(bx, by)
        x1b, y1b = esc(bx + bw, by + 24)
        d.rectangle([x0b, y0b, x1b, y1b], fill=(42, 62, 74), outline=(120, 150, 160))
        rotulo = "Confirmar" if bx == 52 else "Outra imagem (2)"
        d.text(((x0b + x1b) / 2, (y0b + y1b) / 2), rotulo, fill=(255, 251, 202), font=f_texto, anchor="mm")

    png = pasta / "simulacao.png"
    img.save(png)
    return png, texto, letras


def indice_no_ponto(px, py, rect):
    """Dado um ponto na janela, devolve o índice da tecla cujo quadrado o contém (ou None)."""
    dx, dy, dw, dh = rect
    for indice, (cx, cy) in enumerate(_POS):
        x0, y0 = ponto_logico_em_janela(cx - 10, cy - 10, rect)
        x1, y1 = ponto_logico_em_janela(cx + 10, cy + 10, rect)
        if x0 <= px <= x1 and y0 <= py <= y1:
            return indice
    return None


async def simular(args):
    pasta = Path(args.sim_logs)
    logs = pasta / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    resultados = []
    for rodada in range(1, args.simular + 1):
        png, texto, letras = gerar_simulacao(pasta / f"rodada-{rodada}")
        log_arquivo(logs, f"Simulação rodada {rodada}: gerado {texto}")
        inicio = time.time()
        try:
            lido, teclado, indices, rect = await resolver_imagem(png, logs, None, args.modelo)
            pontos = cliques(indices, teclado, rect, None, 1600, 1000)
            # confere cada clique: qual tecla foi acionada?
            digitado = ""
            for px, py in pontos:
                idx = indice_no_ponto(px, py, rect)
                if idx is None:
                    digitado += "?"
                else:
                    digitado += letras[idx]
            ok = digitado == texto and lido == texto
            resultados.append(ok)
            print(
                f"rodada {rodada}: {'OK' if ok else 'FALHA'} "
                f"esperado={texto} lido={lido} digitado={digitado} "
                f"cliques={[(int(round(x)), int(round(y))) for x, y in pontos]} {time.time()-inicio:.1f}s",
                flush=True,
            )
        except Exception as erro:
            resultados.append(False)
            print(f"rodada {rodada}: ERRO {type(erro).__name__}: {erro}", flush=True)
    ok = sum(resultados)
    print(f"Resultado: {ok}/{len(resultados)} rodadas corretas")
    return 0 if ok == len(resultados) else 1


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--conta", type=int, default=1)
    p.add_argument("--logs", help="pasta de logs alternativa")
    p.add_argument("--modelo", default="opus")
    p.add_argument("--dialogo", help="retângulo x,y,w,h do diálogo em pixels da janela")
    p.add_argument("--max-tentativas", type=int, default=2)
    p.add_argument("--registrar", action="store_true", help="só captura e registra; não clica")
    p.add_argument("--simular", type=int, metavar="N", help="rodar N simulações do desafio")
    p.add_argument("--sim-logs", default="/tmp/opencode/captchamina-sim")
    args = p.parse_args()
    try:
        if args.simular:
            raise SystemExit(asyncio.run(simular(args)))
        asyncio.run(servir(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
