---------------------------------------------------------------------
-- AutoGather: TESTE H1/H1b. Versao temporaria da policy AutoKillMonster,
-- instalada so na copia local de teste. O original fica em
-- autogather/ref/configs/autopolicy/autokillmonster.lua.
--
-- SearchTarget (FUN_00854b40 no exe) so devolve matter com o combo "Coletar:" diferente de Nenhuma
-- (autopick 1); com autopick 2 so devolve dinheiro. Por isso o teste precisa de autopick 1.
-- O campo "Duracao" da janela Auto-Cultivo (config.keeping_time) escolhe as etapas:
--   1 minuto (60000 ms)  coletar: chama Pickup uma vez no primeiro matter (so com o jogador presente)
--   qualquer outro       andar: anda ate o primeiro matter, sem coletar;
--                        depois varredura: registra o que SearchTarget devolve, sem se mover
-- Para no fim das etapas, ao morrer ou ao ser atacado. Cada etapa desiste apos 30 s.
-- Registro (se a biblioteca io estiver aberta): userdata\autogather_teste.log
---------------------------------------------------------------------

local LOG_PATH = "userdata\\autogather_teste.log"
local SEARCH_PERIOD = 500	-- ms entre buscas
local SCAN_MAX = 40			-- maximo de objetos registrados por etapa
local TIMEOUT = 30000		-- ms por fase
local SETTLE_TIME = 2000	-- ms de espera por uma acao que nao comecou

local STEP_WALK, STEP_SCAN, STEP_PICKUP = "andar", "varredura", "coletar"
local PICKUP_MARK_MS = 60000	-- "Duracao: 1 minuto" liga o modo coletar
local PHASE_SEARCH, PHASE_WAIT, PHASE_DONE = 0, 1, 2

local function Log(fmt, ...)
	if type(io) ~= "table" then return end
	local ok, msg = pcall(string.format, fmt, ...)
	if not ok then msg = fmt .. " <format: " .. tostring(msg) .. ">" end
	local stamp = "?"
	if type(os) == "table" and os.date then stamp = os.date("%H:%M:%S") end
	local f = io.open(LOG_PATH, "a")
	if f then
		f:write(stamp, " ", msg, "\r\n")
		f:close()
	end
end

local function Pack(...)
	return { n = select("#", ...), ... }
end

-- Chama PlayerAPI.<name> protegido: erro vai para o log e devolve nil.
local function Api(name, ...)
	local fn = PlayerAPI[name]
	if type(fn) ~= "function" then
		Log("PlayerAPI.%s nao existe (%s)", name, type(fn))
		return nil
	end
	local res = Pack(pcall(fn, ...))
	if not res[1] then
		Log("PlayerAPI.%s erro: %s", name, tostring(res[2]))
		return nil
	end
	return unpack(res, 2, res.n)
end

local function PosStr(p)
	if type(p) ~= "table" then return tostring(p) end
	return string.format("(%.1f, %.1f, %.1f)", p.x or 0, p.y or 0, p.z or 0)
end

local function Dist(a, b)
	if type(a) ~= "table" or type(b) ~= "table" then return -1 end
	return GetDistance(a, b)
end

local function Kind(id)
	if IsMatterID(id) then return "matter" end
	if IsNPCID(id) then return "npc" end
	if IsPlayerID(id) then return "player" end
	return "?"
end

local function SortedKeys(t)
	local names = {}
	for k, v in pairs(t) do
		table.insert(names, tostring(k) .. ":" .. type(v))
	end
	table.sort(names)
	return names
end

local function DumpEnvironment()
	Log("==== AutoGather teste: inicio ====")
	Log("libs: io=%s os=%s require=%s dofile=%s loadfile=%s package=%s debug=%s",
		type(io), type(os), type(require), type(dofile), type(loadfile), type(package), type(debug))
	if type(package) == "table" then
		Log("package.path=%s", tostring(package.path))
	end
	local ok, names = pcall(SortedKeys, PlayerAPI)
	if ok then
		Log("PlayerAPI (%s, %d): %s", type(PlayerAPI), table.getn(names), table.concat(names, " "))
	else
		Log("PlayerAPI (%s) nao enumeravel: %s", type(PlayerAPI), tostring(names))
	end
	local globals = {}
	for k, v in pairs(_G) do
		local t = type(v)
		if t == "function" or t == "table" or t == "userdata" then
			table.insert(globals, tostring(k) .. ":" .. t)
		end
	end
	table.sort(globals)
	Log("_G: %s", table.concat(globals, " "))
end

AutoKillMonster = PolicyBase:new(
	{
		config = {},
		steps = {},
		step_index = 0,
		step = nil,
		phase = PHASE_DONE,
		elapsed = 0,		-- ms na fase atual
		search_cnt = 0,		-- ms desde a ultima busca
		scanned = 0,		-- objetos registrados na etapa
		target = 0,
		target_pos = nil,
		saw_action = false,
	})

function AutoKillMonster:Init()
	self:RegisterEvent(EVENT_BEHURT, self.OnEvent_BeHurt)
	self:RegisterEvent(EVENT_CONFIGCHANGED, self.OnEvent_ConfigChanged)
end

function AutoKillMonster:OnEnter()
	self.config = Api("GetConfigData") or {}
	if self.config.keeping_time == PICKUP_MARK_MS then
		self.steps = { STEP_PICKUP }
	else
		self.steps = { STEP_WALK, STEP_SCAN }
	end
	self.step_index = 0
	DumpEnvironment()
	Log("etapas=%s autopick=%s keeping_time=%s petrol_radius=%s pos=%s", table.concat(self.steps, "+"),
		tostring(self.config.autopick), tostring(self.config.keeping_time), tostring(self.config.petrol_radius),
		PosStr(Api("GetPos")))
	if self.config.autopick ~= PICKUP_ALLITEM then
		Log("aviso: com autopick=%s o SearchTarget nao devolve recursos (use Coletar != Nenhuma, autopick 1)",
			tostring(self.config.autopick))
	end
	self:NextStep()
end

function AutoKillMonster:OnLeave()
	Log("policy encerrada (fase %d)", self.phase)
end

function AutoKillMonster:NextStep()
	self.step_index = self.step_index + 1
	self.step = self.steps[self.step_index]
	if self.step == nil then
		self:Finish("teste concluido")
		return
	end
	self.phase = PHASE_SEARCH
	self.elapsed = 0
	self.search_cnt = SEARCH_PERIOD
	self.scanned = 0
	self.target = 0
	self.target_pos = nil
	self.saw_action = false
	Log("---- etapa %d: %s ----", self.step_index, self.step)
end

function AutoKillMonster:Finish(reason)
	if self.phase == PHASE_DONE then return end
	self.phase = PHASE_DONE
	Log("fim: %s", reason)
	Api("StopPolicy")
end

function AutoKillMonster:OnTick(deltatime)
	if self.phase == PHASE_DONE then return end
	if Api("IsDead") then
		self:Finish("personagem morto")
		return
	end
	self.elapsed = self.elapsed + deltatime
	if self.phase == PHASE_SEARCH then
		self:TickSearch(deltatime)
	else
		self:TickWait()
	end
end

function AutoKillMonster:TickSearch(deltatime)
	self.search_cnt = self.search_cnt + deltatime
	if self.search_cnt < SEARCH_PERIOD then return end
	self.search_cnt = 0
	if self.elapsed > TIMEOUT then
		Log("%s: tempo esgotado na busca (%d objetos)", self.step, self.scanned)
		self:NextStep()
		return
	end

	local obj, tid = Api("SearchTarget")
	if obj == nil or obj == 0 then
		if self.step == STEP_SCAN then
			Log("varredura: fim da lista (%d objetos)", self.scanned)
		else
			Log("%s: nenhum matter encontrado (%d objetos)", self.step, self.scanned)
		end
		self:NextStep()
		return
	end

	self.scanned = self.scanned + 1
	local pos = Api("GetObjectPos", obj)
	local kind = Kind(obj)
	local can = "-"
	if kind == "matter" then can = tostring(Api("MatterCanPickup", obj, tid)) end
	Log("#%d id=%s tipo=%s tid=%s pos=%s dist=%.1f podePegar=%s", self.scanned, tostring(obj), kind,
		tostring(tid), PosStr(pos), Dist(Api("GetPos"), pos), can)

	if self.step == STEP_SCAN or kind ~= "matter" or type(pos) ~= "table" then
		Api("SetInvalidObject", obj)
		if self.scanned >= SCAN_MAX then
			Log("%s: limite de %d objetos", self.step, SCAN_MAX)
			self:NextStep()
		end
		return
	end

	self.target = obj
	self.target_pos = pos
	self.phase = PHASE_WAIT
	self.elapsed = 0
	self.saw_action = false
	if self.step == STEP_WALK then
		Log("MoveTo ate id=%s", tostring(obj))
		Api("MoveTo", pos.x, pos.z)
	else
		Log("Pickup(id=%s)", tostring(obj))
		Api("Pickup", obj)
	end
end

function AutoKillMonster:TickWait()
	if Api("HaveAction") then
		if not self.saw_action then
			self.saw_action = true
			Log("acao comecou apos %d ms", self.elapsed)
		end
		if self.elapsed > TIMEOUT then
			Api("CancelAction")
			Log("%s: tempo esgotado esperando a acao", self.step)
			self:NextStep()
		end
		return
	end
	if not self.saw_action and self.elapsed < SETTLE_TIME then return end
	Log("acao terminou apos %d ms (houve acao: %s), dist_final=%.1f, objeto agora=%s", self.elapsed,
		tostring(self.saw_action), Dist(Api("GetPos"), self.target_pos), PosStr(Api("GetObjectPos", self.target)))
	self:NextStep()
end

function AutoKillMonster:OnEvent_BeHurt(attacker)
	Log("atacado por id=%s (%s)", tostring(attacker), Kind(attacker or 0))
	Api("CancelAction")
	self:Finish("atacado")
end

function AutoKillMonster:OnEvent_ConfigChanged()
	Log("config alterada durante o teste")
end

AIManager:RegisterPolicy("AutoKillMonster", AutoKillMonster)
