# Trilha — editor/controle externo de rota

App Qt Quick que lê `build/cliente-rota-N/logs/trilha.tsv` (posição, estado e recursos).
O mapa é o recorte nativo de 512×512 px dos tiles `surfaces\minimaps\world` do cliente:
cobre 1024×1024 m da ilha da Floresta das Canções (0,5 px/m; origem do mundo em
`x=2002..3026`, `z=-3504..-2480`).
O cliente de teste recebe comandos por `logs/trilha.cmd`: `iniciar` (raio, filtros e pontos
`x,z`), `stop`. Os pontos são coordenadas de busca: o recurso pode reaparecer dentro da
pequena área de surgimento (círculo de ~12 m no mapa) e é coletado ao passar pelo raio.

## Compilar e abrir

```bash
cd autogather/externo/build
qmake6 ../trilha.pro && make -j3
./trilha                 # conta 1 (cliente-rota-1)
./trilha --conta 2       # futuro cliente-rota-2
```

## Controles

- Clique esquerdo no mapa: adiciona ponto à rota.
- Clique direito / Ctrl+Z: desfaz; Ctrl+Shift+Z: refaz.
- Limpar: apaga a rota salva.
- Espaço ou **Iniciar/Parar**: envia a rota ao cliente; **Parar** interrompe o Navegador nativo.
- Filtros: Minério, Erva, Madeira; raio 5–30 m.
- Ícones dos materiais extraídos do atlas `iconlist_ivtrm.dds` do cliente.
- Zoom: roda do mouse, botões `+`/`−` ou teclas `+`/`−`; `0` enquadra.
- Arrastar o mapa com o botão do meio do mouse.
- `Q` fecha; `?` mostra atalhos.

## Proteções

- CaptchaMina no `EC.log` ou janela de desafio ativa → o Lua para toda ação (`Bloqueado`).
- Após resposta (manual ou pelo resolvedor), um novo **Iniciar** recomeça a leitura do log.
- O app para se o cliente não confirmar o comando em 5 s ou sumir.

## CaptchaMina (Agent SDK + mouse)

```bash
# dependências (já criadas em .venv)
uv venv .venv --python 3.12
uv pip install --python .venv/bin/python claude-agent-sdk pillow

# resolver ao vivo, conta 1 (entrada por mouse via xdotool)
.venv/bin/python captchamina.py --conta 1

# simulação (imagem sintética + teclado embaralhado)
.venv/bin/python captchamina.py --simular 3
```

O token OAuth vem de `CLAUDE_CODE_OAUTH_TOKEN` ou `~/.claude/.credentials.json`
(nunca é gravado). A ponte Lua escreve `logs/captchamina.estado`, `.teclado` e `.geom`
(retângulos dos botões via `DlgApi.GetItemRect`); o resolvedor clica nas teclas e em
Confirmar com `xdotool`. O retângulo do diálogo pode ser ajustado com `--dialogo x,y,w,h`.
