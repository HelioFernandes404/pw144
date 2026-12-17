"""Prepara a edição de teste exclusivamente na cópia do cliente 2457."""
from hashlib import sha256
import argparse
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory
from shutil import copyfile
import sys

base = Path(__file__).resolve().parent
original = base.parents[1] / "The Classic PW 1.4.4"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--conta", type=int, choices=range(1, 33), metavar="N")
args = parser.parse_args()
pasta_cliente = "cliente-ui-2457" if not args.conta else f"cliente-rota-{args.conta}"
cliente = base.parent / "build" / pasta_cliente
if cliente.resolve() != cliente:
    sys.exit("Pasta de teste não pode ser link")
if args.conta and not cliente.exists():
    run(["cp", "-a", "--reflink=auto", original, cliente], check=True)
if not cliente.is_dir():
    sys.exit(f"Crie uma cópia independente em {cliente}")
for proc in Path("/proc").glob("[0-9]*"):
    try:
        if (proc / "comm").read_text().lower().startswith("elementclient") and (proc / "cwd").resolve() == cliente:
            sys.exit("Feche esta instância antes de atualizar")
    except OSError:
        continue
exe = "ELEMENTCLIENT.EXE"
imagem = (original / exe).read_bytes()
if sha256(imagem).hexdigest() != "d1a0a6b46dd2310a0ff42114ef79b4712aee27843acf4056fc663182ab3d791e":
    sys.exit("Versão diferente da 2457 testada")
# Pickup(id) => modo 0 (item); Pickup(id, 1) => modo 1 (recurso).
# O ID já está salvo na variável local antes da chamada. Usar o espaço
# da segunda gravação para calcular o modo a partir da aridade Lua.
antes = bytes.fromhex("8b7de8 8b4e04 6a00 57 897de8 e8d3abcbff")
depois = bytes.fromhex("8b7de8 8b4e04 8b45d8 48 50 57 e8d3abcbff")
if imagem.count(antes) != 1 or len(antes) != len(depois):
    sys.exit("Chamada Pickup incompatível")
teste = imagem.replace(antes, depois)
anterior = teste
with TemporaryDirectory() as tmp:
    obj = Path(tmp) / "navegador.o"
    raw = Path(tmp) / "navegador.bin"
    run(["as", "--32", base / "navegador.s", "-o", obj], check=True)
    linked = Path(tmp) / "navegador.elf"
    run(["ld", "-m", "elf_i386", "-Ttext=0x84e3ba", obj, "-o", linked], check=True)
    run(["objcopy", "-O", "binary", "-j", ".text", linked, raw], check=True)
    bloco = raw.read_bytes()
    inicio = 0x84e3ba - 0x400c00
    if len(bloco) != 0x7b or teste[inicio:inicio+3] != bytes.fromhex("8b4808"):
        sys.exit("MoveTo incompatível")
    teste = teste[:inicio] + bloco + teste[inicio+len(bloco):]
if (cliente / exe).read_bytes() not in (imagem, anterior, teste):
    sys.exit("Executável de teste modificado por terceiros")
tool = ["node", base.parent / "tools/pck.js"]
pck = original / "interfaces.pck"
run([sys.executable, base / "gerar_painel.py"], check=True)
with TemporaryDirectory(dir=cliente.parent) as tmp:
    src = Path(tmp) / "src"
    run([*tool, "extract", pck, src, r"^interfaces\\ingame(-v1)?\.dcf$"], check=True)
    for name in ("ingame.dcf", "ingame-v1.dcf"):
        path = src / "interfaces" / name
        data = path.read_bytes()
        if b"autogather.xml" in data.lower():
            sys.exit("Janela já registrada")
        path.write_bytes(data.rstrip(b"\r\n") + b"\r\nautogather.xml -10000 -10000 1\r\n")
    copyfile(base / "interfaces/autogather.xml", src / "interfaces/autogather.xml")
    out = Path(tmp) / "interfaces.pck"
    run([*tool, "replace", pck, out, src], check=True)
    out.replace(cliente / "interfaces.pck")
    cfg = original / "configs.pck"
    pasta = Path(tmp) / "cfg"
    run([*tool, "extract", cfg, pasta, r"^configs\\element_client\.cfg$"], check=True)
    arquivo = pasta / "configs/element_client.cfg"
    dados = arquivo.read_bytes()
    secao = "[Settings]".encode("utf-16le")
    if dados.count(secao) != 1 or "register_script" in dados.decode("utf-16").lower():
        sys.exit("Configuração de scripts inesperada")
    arquivo.write_bytes(dados.replace(secao, secao + "\r\nregister_script = 1".encode("utf-16le")))
    out = Path(tmp) / "configs.pck"
    run([*tool, "replace", cfg, out, pasta], check=True)
    out.replace(cliente / "configs.pck")
    binario = Path(tmp) / exe
    binario.write_bytes(teste)
    binario.chmod(0o755)
    binario.replace(cliente / exe)
script = cliente / "script/interfaces/autogather.lua"
if script.resolve() != script:
    sys.exit("Caminho de script inválido")
script.parent.mkdir(exist_ok=True, parents=True)
copyfile(base / "autogather.lua", script)
