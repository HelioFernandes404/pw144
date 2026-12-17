-- Testes offline da policy de teste H1/H1b (patch-teste-h1).
local Sim = require("sim")
local T = require("t")

local POLICY = os.getenv("AG_ROOT") .. "/patch-teste-h1/configs/autopolicy/autokillmonster.lua"
local NPC, M1, M2 = Sim.npc(16), Sim.matter(291), Sim.matter(328)
local SCAN = { autopick = 1, keeping_time = 3600000 } -- andar + varredura
local COLLECT = { autopick = 1, keeping_time = 60000 } -- "Duracao: 1 minuto" = coletar

local function world(opts)
	opts.objects = opts.objects or {
		{ id = NPC, tid = 501, pos = { x = 5, y = 0, z = 5 } },
		{ id = M1, tid = 3001, pos = { x = 10, y = 0, z = 0 }, gather_ms = 3000, yield_tid = 9001 },
		{ id = M2, tid = 3002, pos = { x = 30, y = 0, z = 0 }, gather_ms = 3000, yield_tid = 9002 },
	}
	return Sim.new(opts)
end

local function common(w)
	T.ok(w.stopped, "policy parou com StopPolicy")
	T.ok(not w:has_log("nao simulado"), "usou funcao fora do simulador")
	T.ok(not w:has_log(" erro: "), "erro de API no log")
	T.eq(w.log_path or "userdata\\autogather_teste.log", "userdata\\autogather_teste.log", "arquivo de log")
end

T.case("andar e varredura numa execucao, sem coletar", function()
	local w = world({ config = SCAN }):start(POLICY):run()
	common(w)
	T.eq(w:count("Pickup"), 0, "Pickup")
	T.eq(w:count("MoveTo"), 1, "MoveTo")
	T.ok(w:dist(w.host.pos, w.objects[M1].pos) < 1, "chegou ao matter mais proximo")
	T.log(w, "etapas=andar%+varredura")
	T.ok(not w:has_log("aviso: com autopick"), "aviso indevido")
	T.log(w, "MoveTo ate id=" .. M1)
	T.log(w, "%-%-%-%- etapa 2: varredura")
	T.log(w, "tipo=matter tid=3002")
	T.log(w, "varredura: fim da lista %(2 objetos%)")
	T.log(w, "fim: teste concluido")
end)

T.case("Coletar=Nenhuma: SearchTarget nao devolve matter e o log avisa", function()
	local w = world({ config = { autopick = 0, keeping_time = 3600000 } }):start(POLICY):run()
	common(w)
	T.eq(w:count("MoveTo"), 0, "MoveTo")
	T.log(w, "aviso: com autopick=0")
	T.log(w, "andar: nenhum matter encontrado %(1 objetos%)")
	T.ok(not w:has_log("tipo=matter"), "matter apareceu com autopick 0")
end)

T.case("coletar uma vez so com Duracao de 1 minuto", function()
	local w = world({ config = COLLECT }):start(POLICY):run()
	common(w)
	T.eq(w:count("Pickup"), 1, "Pickup")
	T.eq(w:count("MoveTo"), 0, "MoveTo")
	T.eq(w.inventory[9001], 1, "material coletado")
	T.log(w, "etapas=coletar")
	T.log(w, "acao terminou .*houve acao: true")
	T.log(w, "fim: teste concluido")
end)

T.case("autopick 2 (so dinheiro) nao chega aos recursos", function()
	local w = world({ config = { autopick = 2, keeping_time = 60000 } }):start(POLICY):run()
	common(w)
	T.eq(w:count("Pickup"), 0, "Pickup")
	T.log(w, "coletar: nenhum matter encontrado")
end)

T.case("ataque durante a caminhada para tudo", function()
	local w = world({ config = SCAN })
	w:hurt_at(1000, NPC)
	w:start(POLICY):run()
	common(w)
	T.ok(w.t <= 1100, "parou no tick do ataque")
	T.ok(w:count("CancelAction") >= 1, "cancelou a acao")
	T.log(w, "atacado por id=" .. NPC .. " %(npc%)")
	T.log(w, "fim: atacado")
end)

T.case("morte para tudo", function()
	local w = world({ config = COLLECT })
	w:die_at(1500)
	w:start(POLICY):run()
	common(w)
	T.eq(w.inventory[9001], nil, "nada coletado")
	T.log(w, "fim: personagem morto")
end)

T.case("sem objetos por perto", function()
	local w = world({ config = SCAN, objects = {} }):start(POLICY):run()
	common(w)
	T.eq(w:count("MoveTo"), 0, "MoveTo")
	T.log(w, "andar: nenhum matter encontrado %(0 objetos%)")
	T.log(w, "fim: teste concluido")
end)

T.case("recurso inacessivel nao trava a coleta", function()
	local w = world({
		config = COLLECT,
		objects = { { id = M1, tid = 3001, pos = { x = 10, y = 0, z = 0 }, reachable = false } },
	}):start(POLICY):run()
	common(w)
	T.ok(w.t < 40000, "desistiu dentro do limite")
	T.eq(w:count("CancelAction"), 1, "CancelAction")
	T.log(w, "coletar: tempo esgotado esperando a acao")
end)

T.case("coleta bloqueada pelo desafio nao gera material", function()
	local w = world({ config = COLLECT })
	w.blocked = true
	w:start(POLICY):run()
	common(w)
	T.eq(w.inventory[9001], nil, "material")
	T.log(w, "objeto agora=%(10%.0")
end)

T.case("sem biblioteca io a policy ainda termina", function()
	local w = world({ config = SCAN, io = false }):start(POLICY):run()
	T.ok(w.stopped, "parou")
	T.eq(table.getn(w.log), 0, "linhas de log")
	T.eq(w:count("MoveTo"), 1, "MoveTo")
end)

T.finish()
