# AGENTS.md — The Classic Games / cliente PW 1.4.4

Guia para agentes que forem inspecionar ou estender o cliente `ELEMENTCLIENT.EXE`
(build 2457, PE32 i386, base `0x400000`) e o app externo `Trilha`.

## Regras de segurança

- Não altere o cliente original em `The Classic PW 1.4.4/`.
  - `configs.pck` original: MD5 `5418428e7a3940c3d6f60ddd7a2da367`.
  - `ELEMENTCLIENT.EXE` original: SHA-256 `d1a0a6b46dd2310a0ff42114ef79b4712aee27843acf4056fc663182ab3d791e`.
- Testes com Lua/patch vão em cópias independentes em `autogather/build/cliente-rota-N`.
  Use `python3 autogather/interno/preparar.py --conta N` (com o cliente fechado).
- CaptchaMina: *Resolver/automatizar*. sera feito com auth token do claude code usando SDK do agents para essa fucionalidae.
  - Sinal no log: linha `TC144 captchamina:` em `logs/EC.log`.
  - Janela do desafio: `Win_TC144CaptchaMina`.
  - Punição é server-side (`TC144 captchamina: punished ...`); não há contorno pelo cliente.
- Não gravar senhas nem tokens em arquivos/logs. Credenciais ficam no keyring:
  `secret-tool lookup app theclassicpw campo usuario|senha`.
- Não rode duas instâncias sobre a mesma pasta de logs; cada conta precisa da sua cópia/pasta.
- Ao usar `sudo`/`ptrace_scope`, peça autorização ao usuário; não presuma senha.

## Abordagem preferida para soluções (white-box / memória)

Neste projeto, preferir resolver features via **memória do processo + funções internas do
client** em vez de tela/visão/teclado/mouse — assim não depende de mouse, teclado ou captura
de tela para destravar/automatizar algo.

- **Leitura/introspecção de memória**: *process memory reading / memory introspection /
  memory scraping* (`/proc/<pid>/mem`, `ReadProcessMemory`, `ptrace`).
- **Chamar funções do próprio client**: *in-process function calling / internal function
  invocation / native call injection* (ponte Lua `DlgApi`/`PlayerAPI` e funções internas).
- **Conjunto**: *white-box automation / memory-based automation / process instrumentation*;
  na prática de jogos, *external memory-based bot/tool* (vs. *internal*, código dentro do
  processo).
- **Base de entendimento**: *reverse engineering (RE) / dynamic analysis* (Ghidra, RTTI,
  vtables, disassembly).
- **Não usar, nem como fallback**: *screen scraping / computer vision / OCR* e
  *input injection / synthetic input automation* (mouse/teclado sintéticos via `xdotool`).
  **Única exceção**: no CaptchaMina é permitido capturar a tela (`grim`) só para a IA
  (Agent SDK) ler a imagem do desafio.
- CaptchaMina: a **resposta** vai **estritamente** por `SetItemText`/`OnCommand` (funções do
  client); **sem fallback** para clique/mouse. Se falhar, aprofundar o mapeamento em memória.
  Ver `autogather/docs/challenge-captchamina.md`.

## Como iniciar o cliente de teste

Prefixo Wine: `~/.local/share/wineprefixes/theclassicpw`.

```bash
cd "The Classic PW 1.4.4"
WINEPREFIX=~/.local/share/wineprefixes/theclassicpw wine ELEMENTCLIENT.EXE startbypatcher
```

A cópia de teste usada pelo app é gerenciada por:

```bash
python3 autogather/interno/preparar.py --conta 1
```

Ela contém a ponte Lua oculta (`autogather/interno/autogather.lua` em
`script/interfaces/autogather.lua`), registrada em `Win_AutoGather` 1x1 fora da tela.
O painel visível antigo foi removido; a interface é o app externo `autogather/externo/`.

### Autologin nativo (sem digitar senha)

```bash
autogather/scripts/autologin-cliente.sh --conta 1 --area "The Classic PW" --role Heliox --escolher "379,710"
```

Comando equivalente:

```bash
wine ELEMENTCLIENT.EXE startbypatcher user:LOGIN pwd:SENHA area:"The Classic PW" role:"NICK"
```

- `user:`/`pwd:` vêm do keyring (não gravar senha); `area:` é o **grupo** de servidores
  (não o nome do servidor), `role:` é o nick exato do personagem.
- O cliente preenche login/personagem, mas a lista de servidores continua na tela: é preciso
  um clique em **Escolher** (`--escolher X,Y`). Janela lateral 911×1023 usa `379,710`; janela
  original 1600×1000 usa o `PRE_LOGIN` de `live/calibracao.env`.
- Depois do clique entra no mundo sozinho (marca `DoOvertimeCheck(...iCheckID=1`/`SetServerTime`).
- Caveat: a senha fica visível na linha de comando do processo enquanto o cliente roda.

## Ler a memória do processo

O cliente Wine aparece como processo `ELEMENTCLIENT.E` (nome truncado) e janela X11
classe `elementclient.exe`.

```bash
pid=$(pgrep -x ELEMENTCLIENT.E)
# ou:
# wid=$(xdotool search --onlyvisible --class elementclient | head -1)
# pid=$(xdotool getwindowpid "$wid")
cat /proc/sys/kernel/yama/ptrace_scope
```

- **Sem sudo (preferido)**: lance o cliente via `autogather/externo/nos.py --conta N -- <autologin...>`.
  Ele vira child-subreaper, o cliente fica descendente e `/proc/<pid>/mem` é legível com
  `ptrace_scope=1`. Também publica `logs/trilha.nos` (nós vivos; os IDs de recurso mudam).
- Se `ptrace_scope` for `0`, leitura direta de `/proc/<pid>/mem` funciona como usuário.
- Se for `1`, peça autorização ao usuário e use `sudo` para abrir/ler, ou (com autorização
  explícita) `sudo sysctl -w kernel.yama.ptrace_scope=0`. Evite deixar `0` sem necessidade.
- Endereços do Wine correspondem ao espaço virtual do PE; ponteiros são `u32` little-endian.
  Leia sempre os ponteiros globais de novo a cada sessão: `game`/`world`/objetos mudam.

Exemplo mínimo em Python:

```python
import os, struct
pid = int(os.popen("pgrep -x ELEMENTCLIENT.E").read().split()[0])
fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)
def u32(a): return struct.unpack("<I", os.pread(fd, 4, a))[0]
def i32(a): return struct.unpack("<i", os.pread(fd, 4, a))[0]
def f32(a): return struct.unpack("<f", os.pread(fd, 4, a))[0]
def read(a, fmt): return struct.unpack("<" + fmt, os.pread(fd, struct.calcsize("<" + fmt), a))
```

Use `try/except` para ponteiros inválidos e limite iterações de estruturas circulares.

## Mapa de memória observado (build 2457)

Todos os endereços são virtuais do módulo (`0x400000`), e os offsets foram observados
em sessão viva. Valide vtables/faixas antes de confiar em um ponteiro.

### Globais e jogador

| Caminho | Conteúdo |
|---|---|
| `u32(0x010a7bcc)` | objeto `game` (ex.: `0x10a9810`) |
| `u32(game + 0x04)` | `engine`; `u32(engine + 0xac)` = câmera `A3DCamera` (vtable `0xe89b04`) |
| `u32(game + 0x1c)` | `p1` (gerenciador do jogador) |
| `u32(p1 + 0x14)` | `world` atual |
| `u32(p1 + 0x28)` | objeto `host`/jogador (vtable observada `0xdeaec0`) |
| `u32(0x0108b70c + 0x24)` | `CECPlayerWrapper` (vtable `0xe25288`); `+0x04` = host; pos floats `+0x18/+0x1c/+0x20` |

No objeto `host`:

| Offset | Conteúdo |
|---|---|
| `+0x3c`, `+0x40`, `+0x44` | posição XYZ (`f32`), em metros |
| `+0x13f8` | **ponteiro** (`u32`) para o action manager |
| `+0xc/+0x14`, `+0x2c/+0x34`, `+0x4c/+0x54`, `+0x10/+0x50` | orientação/rotação/flags observadas |
| `+0x764` bit 7 | flag usada em checagens de coleta (`Pickup`) |

### Mundo, matters (recursos) e NPCs

- `u32(world + 0x20)` = gerenciador de NPCs.
- `u32(world + 0x24)` = gerenciador de **matters** (recursos e itens no chão).
- Hash table do gerenciador:
  - `u32(man + 0x1c)` = array de buckets (`u32[]`)
  - `u32(man + 0x28)` = quantidade de buckets
  - nó do bucket: `u32(node + 0x00)` = próximo, `u32(node + 0x04)` = objeto, `u32(node + 0x08)` = chave/id.
- Objeto matter (`u32(obj + 0xb4) == 8`):
  - posição `f32` em `+0x3c/+0x40/+0x44`
  - id em `+0x110`, `tid` em `+0x114`
  - `u8(obj + 0x150) == 2` indica nó de coleta de recurso
  - distância em `+0x158`
- Objeto NPC (`u32(obj + 0xb4) == 6`):
  - posição `+0x3c/+0x40/+0x44`, id `+0x118`, `tid` `+0x11c`
- Chaves de recursos observadas começam por `0xc01018..`/`0xc01019..`; podem ser restauradas
  pelo servidor ao relogar. Não associe a posição a um ponto fixo: o nó pode reaparecer
  dentro de uma área pequena (~15 m); use raio de área, não igualdade exata.

Tabela offline de recursos: `autogather/externo/recursos.tsv` (`tid`, grupo, nome).

### Câmera e projeção mundo → tela

No objeto da câmera (`u32(engine + 0xac)`):

- `+0x14`: eye XYZ (`f32` ×3)
- `+0x68`: view matrix 4×4 (`f32` ×16)
- `+0xa8`: projection matrix 4×4
- `+0xe8`: **view × projection** 4×4 (`f32` ×16), linha-vetor estilo D3D

```python
# M = ler 16 float32 em camera+0xe8; linha-vetor: clip = [x,y,z,1] * M
cx = x*M[0] + y*M[4] + z*M[8]  + M[12]
cy = x*M[1] + y*M[5] + z*M[9]  + M[13]
cz = x*M[2] + y*M[6] + z*M[10] + M[14]
cw = x*M[3] + y*M[7] + z*M[11] + M[15]
sx = ((cx/cw)*0.5 + 0.5) * W
sy = (0.5 - (cy/cw)*0.5) * H
```

`W,H` são o tamanho em **pixels X11** da janela (`xdotool getwindowgeometry --shell`).
No monitor com escala 1,25, janela lógica Hyprland `1280×800` = X11 `1600×1000`.
Confira `cw > 0` e recorte HUD/mm/chat ao filtrar cliques.

### Action manager / estado de coleta

- `am = u32(host + 0x13f8)` (vtable observada `0xdeb1b0`).
- `g = u32(am + 0x38)` (grupo atual 0..2).
- Grupo `g`: vetor `u32(am + 0x08 + 16*g)`, contagem `u32(am + 0x14 + 16*g)`.
- Cada entrada é ponteiro para objeto de ação: `vtable` em `+0`, id em `+4`.
  - id `0x0` = idle/ocioso
  - id `0x2` = andando (navegação)
  - id `0xb` = ação de coleta; flag `u8(obj + 0x28)` = 1 durante o cast/coleta
- `PlayerAPI.HaveAction()` / `IsGathering` em Lua usam essa estrutura; pelo cliente externo
  leia a memória para não depender da UI.

### Ponte Lua ↔ app externo

A cópia de teste carrega `autogather/interno/autogather.lua` como diálogo oculto
`Win_AutoGather`. Ela lê `logs/trilha.cmd`, chama `PlayerAPI` e grava `logs/trilha.tsv`:

- `trilha.cmd`: `<epoch> <token> <raio> <flags:Ore|Herb|Wood> <x,z> ...` ou `stop`.
- `trilha.tsv`: cabeçalho `epoch  x  z  sessão  running  passo  coletados  status`,
  seguido de 15 linhas `kind  label  wx  wz  live` (ou conforme tabela de nós do Lua).
- O app `autogather/externo/` lê o TSV e escreve o CMD por arquivo atômico.
- Escritas de `trilha.tsv` pelo Lua não são atômicas; o app ignora snapshots parciais
  (cabeçalho 8 campos, 16 linhas, 5 colunas por linha) por até 3,5 s.

## Mapas e ícones do cliente

### Terreno (MiniMaps)

Tiles em `surfaces\minimaps\world\RRCC.dds` (23 linhas `RR` × 16 colunas `CC`,
256×256 px cada; `pck.js extract`). Para a ilha da Floresta das Canções/build 2457:

- Escala: `0,5 px/m` no mapa completo (`full_x = 2048 + world_x/2`,
  `full_y = 2816 - world_z/2`).
- O app usa recorte 512×512 em `full_px (3049,4056)`, correspondente a
  `x 2002..3026`, `z -3504..-2480` (`autogather/externo/floresta.png`).
- Confirme o alinhamento antes de reutilizar a fórmula em outra zona/versão.

### Ícones de itens/materiais

- Atlas: `surfaces\iconset\iconlist_ivtrm.dds` + `iconlist_ivtrm.txt` (GBK).
- Cabeçalho do TXT: `32`, `32`, `102`, `128`; na prática o atlas 4096×4096 usa
  células de **32×32 com 128 colunas** (`col = índice % 128`, `linha = índice // 128`).
- O índice é a linha do TXT após as 4 primeiras linhas; o nome do arquivo está após o
  nome do item (`NNN_nome.dds`). Recorte com `magick -crop 32x32+X+Y`.
- Nomes de itens em `data/elements.data` (UTF-16LE, localizado em PT-BR); perto de cada
  registro de `Models\Matters\...` há um caminho GBK `Surfaces\图标\...\nome.dds`.
  Use o primeiro ícone após o nome do item para associar material → ícone.
- Mapa de ícones do app `Trilha`: `autogather/externo/icons/*.png`, selecionado em
  `Main.qml` por `kind` + `label`.

## PCKs e Ghidra

- Ferramenta PCK (Angelica v0x00020002): `node autogather/tools/pck.js list|extract|replace`.
- `configs.pck`/`interfaces.pck` só devem ser alterados em cópia de teste; `pck.js replace`
  preserva bytes/entradas não alteradas.
- Ghidra 12.2 + pyghidra 3.2.0 em `~/.omp/ghidra`; o projeto de análise usado fica fora do
  repositório (`/tmp/re/proj`, temporário). Regenere com scripts próprios se precisar.
- Strings/dados úteis: `TC144 materiaismapa` (S2C 1120), `TC144 iconesmapa`,
  `TC144 captchamina`, `CDlgWorldMap`, `CDlgMiniMap`, `PlayerAPI`.

## Validação rápida

1. `luac5.1 -p autogather/interno/autogather.lua`
2. `python3 autogather/interno/preparar.py --conta N` com o cliente fechado.
3. Compilar app: `cd autogather/externo/build && qmake6 ../trilha.pro && make -j4`.
4. Conferir `logs/trilha.tsv` fresco (< 4 s), `logs/EC.log` sem `captchamina` nova,
   e testar Iniciar/Parar com pouco risco (pare após a primeira coleta).
5. Ao final, confirmar hashes do cliente original com `md5sum`/`sha256sum` acima.
