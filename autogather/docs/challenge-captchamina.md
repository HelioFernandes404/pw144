# Desafio anti-bot de coleta (CaptchaMina)

## Pendente para a próxima sessão — painel interno (16/12/2026)

O painel iniciou a coleta de Cascalho no cliente de teste. Às 17:50:18 apareceu o desafio; às 17:50:19 o painel bloqueou novas coletas. O jogador informou que respondeu manualmente. Recebimento do material e retomada não confirmados.

Em `interno/autogather.lua`, `safe()` mantém `blocked` ativo durante a sessão. Falta definir e validar como reconhecer o fim da verificação e permitir um novo clique manual em **Iniciar**. O comportamento da policy abaixo é do protótipo anterior.

## O que é

Verificação anti-bot do servidor The Classic, aplicada à coleta de materiais. Evidência: strings do `ELEMENTCLIENT.EXE` (build 2457) e o layout `interfaces\tc144_captchamina_janela.xml` (cópia em `ref/interfaces/`).

- O servidor envia um desafio (imagem). O cliente abre a janela "Verificação anti-bot" (`CDlgTC144CaptchaMina`).
- O jogador responde num teclado virtual (`Btn_Tecla%02d`) cujas teclas mudam de lugar a cada imagem. Há prazo e limite de tentativas.
- Se o desafio não for respondido, o servidor bloqueia a coleta daquele material por um tempo ou bloqueia a conta por dias e desconecta o jogador (`punished (type %d, %d min)`).
- Se a janela não puder ser criada, o cliente avisa o servidor (`C_SEM_JANELA`). Esconder ou suprimir a janela não evita a punição.

## Comportamento do Auto Gather

1. Quando o desafio aparece, o Auto Gather **para** (`PlayerAPI.StopPolicy()`).
2. O aviso ao jogador é a própria janela do desafio, que o cliente abre normalmente. Com a policy parada, o overlay "Autocultivo..." (`Win_AutoPolicyPF`) também some. Isso ainda precisa ser confirmado em jogo.
3. O jogador responde o desafio manualmente e liga o Auto Gather de novo pelo botão "Iniciar".

### Limitação: a policy não enxerga o desafio

A `PlayerAPI` (33 funções, lista em `etapa2-inventario.md`) não tem função nem evento para o desafio. Por isso a parada usa um sinal indireto, que é só estimado:

- Contar as tentativas de coleta seguidas que não aumentam a quantidade do material no inventário (`PlayerAPI.GetItemCount`).
- Ao passar de N tentativas ou T segundos sem ganho, chamar `StopPolicy()`.

Esse limite precisa ser menor que o prazo do desafio, que ainda não foi medido, para o jogador ter tempo de responder. A calibração fica para a fase de testes.

## Automação em desenvolvimento (16/12/2026)

Por decisão do dono do projeto: **white-box**, sem mouse/teclado/tela como solução nem
fallback (ver `AGENTS.md`). O desafio é lido com o Claude Agent SDK (token OAuth, sem gravar
token) e respondido **pelas funções do client** (`SetItemText` + `OnCommand`).

- **Detecção automática**: Lua publica `logs/captchamina.estado` a cada segundo
  (`DlgApi.IsDialogShow("Win_TC144CaptchaMina")`); o solver usa `captcha_aberto(logs)`.
- **Mapeamento via funções do client (memória)**: a ponte Lua publica
  - `logs/captchamina.estado` (`<epoch> <visivel> <bloqueado>`);
  - `logs/captchamina.teclado` (`NN=letra` por `DlgApi.GetItemText`);
  - `logs/captchamina.geom` (retângulos crus de cada `Btn_TeclaNN`/`Btn_Confirmar` por
    `DlgApi.GetItemRect` + `GetWindowRect`/`GetWindowScale`; `GetItemRect` devolve tabela
    com campos `x`, `y`, `width`, `height`).
- Constantes RE do build 2457: `FUN_00491bb0` devolve o AUI manager via
  `game(0x10a7bcc) → +0x1c → +0x10 → +0x8`; `manager.vtbl[0x34]` = `GetDialog`;
  `dialog → 0xb16690(nomeItem)` = controle; `GetItemText` usa `controle.vtbl[0x40]`
  (`controle.vtbl[0x44]` = `SetText`). Registro DlgApi em `FUN_00b488d0`.
- Simulação (sem desafio real):
  `.venv/bin/python autogather/externo/captchamina.py --simular 3` valida leitura e mapeamento.

## RE: entrada via função do client (SetItemText + OnCommand)

Build 2457 (`ELEMENTCLIENT.EXE`):

- Tabela de comandos do `CDlgTC144CaptchaMina` (`FUN_0045b860`):
  - `confirmar` → `0xa98960` (lê o edit `DEFAULT_Edt_Resposta` e envia; exige ≥1500 ms de janela)
  - `tecla_*` → `0xa990a0` (anexa o caractere ao edit via `SetText`)
  - `apagar` → `0xa991d0`, `trocar` → `0xa99340`
- `DlgApi.SetItemText(dlg, item, texto)` (`0xb3b420`) chama `controle.vtbl[0x44]` = `SetText`
  no `AUIEditBox` (`DEFAULT_Edt_Resposta`).
- `DlgApi.OnCommand(dlg, cmd)` (`0xb38e30`) chama `manager.vtbl[0x14](cmd, dialog)`.
- `DlgApi.GetItemText` (`0xb3b6f0`) usa `controle.vtbl[0x40]` = `GetText`.
- `GetItemRect` devolve uma **tabela** Lua (não 4 valores); o Lua novo despeja os campos em
  `logs/captchamina.geom`.

Fluxo escolhido (app → Lua), **sem mouse/teclado sintético**:
1. Solver escreve `logs/captchamina.resposta` (`<epoch> <seq> <codigo>`).
2. Lua: `DlgApi.SetItemText("Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta", codigo)` e,
   no tick seguinte, `DlgApi.OnCommand("Win_TC144CaptchaMina", "confirmar")`.
3. O solver aguarda o diálogo fechar; se não fechar, relê/reenvia via client (com limite).
   Não há fallback de clique/mouse.

## Pendente para validar (client path)

- Em challenges 9/10 o Lua executou `SetItemText` e `OnCommand("confirmar")` sem erro, mas o
  diálogo continuou aberto. Adicionado log de `GetItemText("DEFAULT_Edt_Resposta")` após
  `SetItemText`/confirmar para ver se o texto entrou e/ou se o comando confirmou.
- Se `OnCommand` não despachar, aprofundar memória (vtable/`manager.vtbl[0x14]` ou chamar o
  handler `0xa98960` diretamente). Mouse removido do solver (sem fallback).

## Decisão anterior (histórico)

O protótipo anterior considerava automatizar o desafio fora de escopo; essa decisão
foi substituída pela automação via Agent SDK descrita acima.
