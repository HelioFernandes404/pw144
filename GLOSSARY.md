# The Classic Games: PW 1.4.4 client automation

External (white-box) automation of The Classic server's Perfect World 1.4.4 client: material gathering, Auto Farm, anti-bot challenge solving and keeping the session in the game.

## Language

**Core**:
The part of the system that reads and acts on the Client process; everything that is not AI.
_Avoid_: backend, engine, motor

**Bridge**:
Interim channel through which the Core requests actions that a Lua script inside the Client executes.
_Avoid_: ponte, internal, interno

**Daemon**:
The per-account Core process that owns all state and decides what the Client does.
_Avoid_: agent, gerente, supervisor, vigia

**Payload**:
Native code injected into the Client that executes the Daemon's commands using the Client's own functions.
_Avoid_: hook, DLL, injected code

**Account**:
One game login with one character, run by its own Daemon and Client copy.
_Avoid_: conta, profile, user

**Route**:
Where an Account gathers: a Route Area plus optional Route Waypoints for patrol; each Account owns exactly one.
_Avoid_: trilha, rota, path, trail

**Route Memory**:
What each place of a Route has cost so far (Gatherings, attacks, seconds), used to weigh the Mine choice.
_Avoid_: learned route, heat map, risk map

**Mine**:
A gatherable object placed in the world (an iron ore rock, a nectar plant); the game's own term.
_Avoid_: node, nó, matter, resource, recurso

**Mine Category**:
The game's classification of a Mine: wood, metal, stone, energy, herb, special or chest.
_Avoid_: ore, kind, type, flags

**Material**:
An item obtained from gathering a Mine; one gathering may yield one or more Materials.
_Avoid_: drop, loot, resource, recurso

**Gathering**:
One complete attempt to collect a Mine, from approaching it to confirming it is gone; ends as gathered or failed.
_Alias (pt-BR, in conversation and the CLI only)_: mineração (CLI: `mineracao`)
_Avoid_: pickup, collect

**Challenge**:
An anti-bot test the server opens in the Client that must be answered in time; CaptchaMina is the only kind today.
_Avoid_: captcha, desafio, CaptchaMina (as the general term)

**Incident**:
An abnormal situation the Daemon detects and records with its surrounding events, state and a memory dump.
_Avoid_: crash, error, problema

**Route Area**:
The polygon of (x, z) points that bounds a Route; only Mines inside it are gathered.
_Avoid_: zone, region, área, polígono

**Route Waypoint**:
One (x, z) point of a Route the character patrols through only when the server's Mine list is unavailable (fallback).
_Avoid_: waypoint alone, ponto, passo, step

**Route Session**:
One continuous period a Route runs, from start until it is stopped or the session drops; statistics are kept per Route Session and per time window.
_Avoid_: lap, rodada, ciclo, loop, run

**Client**:
The game process (`ELEMENTCLIENT.EXE`) of one account, running from its own copy of the game files.
_Avoid_: game, jogo, exe

**Auto Farm**:
The mode in which an Account levels its character by killing mobs, choosing where to hunt by its level and using potions, skills and attribute points on its own.
_Avoid_: Auto Cultivo, cultivo, grind, farm, hunt, update

**Auto Quest**:
The mode in which an Account takes tasks from NPCs, carries out their objectives and returns them for the reward, one after another, on its own. On the active Tasks only, the user accepts, and Auto Quest does the rest; the final hand-in is its own or the user's, as configured.
_Avoid_: auto missão, quest bot, questing

**Job**:
One thing asked of the character by command (go somewhere; accept, deliver or do one Task), with an id, a progress and an outcome read back from memory. One at a time.
_Avoid_: command, action, errand

**Task**:
A quest as the game defines it: given by one NPC, with objectives, returned at an NPC for a reward; it may hold sub-tasks.
_Avoid_: quest, missão (in code and docs)

**Hunting Ground**:
An area where Auto Farm kills mobs, derived from where mobs of a level band spawn.
_Avoid_: área de mobs, spot, farm area, map zone

**Rotation**:
The ordered, conditional list of skills a class uses in combat.
_Avoid_: combo, macro, sequência

**Mobada**:
Gathering several monsters together and killing them at once, in a group with other players. The user plays it by hand; it is not automated.
_Avoid_: pull, AoE farm, trem

**Mount**:
The pet of the corral that the character rides (not a fighting pet); it is fed Água Fresca.
_Avoid_: horse, montaria (in code and docs), ride (as a noun)

**Knowledge Tree**:
What the user said and what play showed about the game, one sourced and dated entry at a time (`knowledge/`, `tcg know`).
_Avoid_: wiki, memory, base de conhecimento, notes (those are `re/notes/`)

**TK**:
The repeatable Task "Castigo e Louvor", available from level 60, which an Account accepts by spending a token bought from the Task's NPC; one Tier per 5-level band.
_Avoid_: Castigo e Louvor (in code and docs), tarefa do token, TK quest

**Tier**:
One level band of TK (60–64, 65–69, 70–74, …), with its own root Task, token and reward.
_Avoid_: faixa, nível da TK, band
