# Handoff (user research, 2026-12-19): Auto Quest leveling 1-60

Source: the user's research with another assistant, pasted as-is below. Not yet checked against
the server or the Client data; treat routes, NPCs and coordinates as leads.

## Objetivo

Automatizar o UP do nível 1 ao 60 através de missões, com mínima intervenção manual e sem
dependência de grupo.

## Servidor

- The Classic PW 1.4.4 — Genesis
- EXP de mobs: 1x
- EXP de quests: 3x
- Drop: 2x
- Hiper EXP: máximo 4x

Fonte: https://pw144.theclassic.games/about

## Decisões tomadas

- Sem BH.
- Sem DG na rota automática.
- Cultivos separados da rota automática.
- Sem dependência de PT.
- Evitar bosses e elites difíceis.
- Minimizar deslocamento e grind.
- Priorizar missões compatíveis com automação.

## Rota automática — auto_leveling

- 01–19: Missões comuns da cidade inicial.
- 20–24: Cidade do Dragão Oeste.
- 24–29: Mina e arredores.
- 30–34: Vila das Orquídeas.
- 35–39: Vila dos Pescadores.
- 40–43: Tribo dos Ventos + Pilar Esquisito parcial.
- 44–49: Cidade do Pôr do Sol.
- 50–52: Vila das Flechas + King Yu.
- 53–55: Cidade da Perdição.
- 56–59: Missões regionais + Lara Yaonovich (57+).
- 60+: Avaliar TK e Quest Pública.

## Classificação das missões

- **AUTO:** matar mobs comuns; coletar recursos; entregar itens; conversar com NPCs; exploração
  por coordenadas, quando suportada.
- **CONDITIONAL:** Pedra Doida; Pilar Esquisito; missões com limite de tempo; missões aquáticas ou
  aéreas; missões com itens especiais; missões com pré-requisitos de cultivo.
- **MANUAL:** cultivos; bosses difíceis; dungeons; missões que exigem grupo; etapas complexas do
  Pilar Esquisito.
- **EXCLUDE:** BH; missões PvP; missões dependentes de outros jogadores.

## Missões especiais

### Pedra Doida
- Nível 30+, diária, NPC Alicia Moon (530, 641).
- 30–39: pedras nível 1; 40–59: pedras nível 2.
- Automatizar caso exista suporte para compra, combinação e entrega de itens.

### Pilar Esquisito
- Nível 40 na versão clássica; início no Ancião da cidade natal; Pilar (669, 353).
- Continuação no nível 51; recompensas individuais de até 200k XP base.
- Guardar as 7 Medalhas de Honra Abissal.
- Executar apenas etapas compatíveis com automação; não bloquear a rota principal caso falhe.

## Rota manual — manual_cultivation

Cultivos dos níveis 09, 19, 29, 39, 49, 59: executar separadamente, preferencialmente em lote,
quando o personagem estiver mais forte. Cultivos desbloqueiam habilidades e podem ser
pré-requisitos de outras missões: monitorar impacto no combate e na disponibilidade de quests.

## Estratégia de execução

- Agrupar missões por região e por mobs compartilhados.
- Priorizar maior XP por minuto; diálogo e coleta de baixa complexidade.
- Desbloquear teleportes disponíveis; evitar viagens longas com pouca recompensa.
- Reavaliar missões disponíveis a cada level; pular quests travadas e registrar motivo.
- Usar grind como fallback quando necessário.

## Dados necessários por missão

quest_id, name, min_level, max_level, prerequisites, cultivation_required, start_npc,
start_coordinates, objective_type, target_id, target_quantity, target_coordinates, end_npc,
end_coordinates, base_xp, estimated_server_xp, estimated_duration, automation_type,
requires_party, requires_boss, priority.

## Pendências de pesquisa

- Mapear todas as quests compatíveis do 1 ao 60; IDs reais na database 1.4.4.
- Dependências de cultivo; confirmar 3x nas missões especiais; missões customizadas do servidor.
- XP acumulada por faixa; gaps de XP sem BH e cultivo; spots de grind para os gaps.
- Otimizar rota por distância e XP/minuto; validar por raça e classe.

## Fontes

- Servidor: https://pw144.theclassic.games/about
- Ranking: https://ranking.theclassic.games/pw144
- Database Genesis BR 1.4.4: https://www.pwdatabase.net/br/
- Pilar Esquisito: https://guiademissoespwbr.blogspot.com/2014/03/pilar-esquisito-by-ctrln-draco-primeira.html
- Quests 20–29: https://perfectworldpw.webnode.com.br/quests%2Cmis%C3%A3o/quests-gerais-20-ao-29-/
- Quests 30–39: https://pw-quests.blogspot.com/2010/10/quests-30-39.html
- Quests 40–49: https://weyload.blogspot.com/2009/11/quest-missao-perfect-world-pw-lv-40-49.html
- Quests 50–59: https://pw-quests.blogspot.com/2010/10/quests-50-59.html

## Status (from the handoff)

Pesquisa preliminar concluída; rates oficiais confirmadas; rota regional proposta; mapeamento
individual das quests e validação no servidor pendentes.
