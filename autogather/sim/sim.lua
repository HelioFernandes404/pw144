-- Simulador offline da PlayerAPI do AutoPolicy (Lua 5.1, mesmo runtime do cliente).
--
-- Ele modela o cliente onde a analise estatica do exe deu fatos, e HIPOTESES no resto:
--   * SearchTarget (FUN_00854b40): NPCs sempre; matters so com autopick ~= 0; com autopick 2 so dinheiro
--     (tid 3044); devolve o candidato valido mais proximo dentro de search_range (ordenacao: hipotese);
--   * MoveTo anda em linha reta no plano x/z a `speed` m/s;
--   * Pickup anda ate o objeto (ate `reach` m), coleta por gather_ms e o recurso some;
--     objeto com reachable=false prende a acao (o personagem nunca chega);
--   * GetObjectPos de objeto inexistente devolve nil;
--   * com `blocked` (desafio anti-bot sem resposta) a coleta termina sem material.
-- Funcoes da PlayerAPI que o simulador nao modela levantam erro, para que um uso inesperado apareca.

local Sim = {}
Sim.__index = Sim

local ROOT = assert(os.getenv("AG_ROOT"), "AG_ROOT nao definido")
local REF = ROOT .. "/ref/configs/autopolicy/"
local REAL_IO = io
Sim.REAL_IO = REAL_IO

local API_NAMES = {
	"MoveTo", "CancelAction", "SearchTarget", "GetSelectedTarget", "SelectTarget", "Unselect",
	"NpcCanAttack", "NormalAttack", "StopPolicy", "HaveAction", "AddIdleAction", "GetItemIndex",
	"GetItemCount", "GetPos", "SetInvalidObject", "IsInSanctuary", "IsMonsterAttackMe",
	"IsRevivedByOther", "AcceptRevive", "ReviveByItem", "ReviveInTown", "GetConfigData",
	"SetForceAttack", "GetHostOrigPos", "GetObjectPos", "CastComboSkill", "CastSkill", "UseItem",
	"MatterCanPickup", "Pickup", "IsPlayerInSlice", "GetWeaponEndurance", "IsDead",
}

local MONEY_TID = 3044

function Sim.npc(n) return 0x80000000 + n end
function Sim.matter(n) return 0xC0000000 + n end
local function is_matter(id) return id >= 0xC0000000 end

local function copy(p)
	return { x = p.x, y = p.y, z = p.z }
end

function Sim.new(opts)
	opts = opts or {}
	local config = {
		autopick = 0, petrol_radius = 500, keeping_time = 3600000, assist_interval = 60000,
		attack_skill = { id = -1, is_combo = false }, assist_skill = { id = 0, is_combo = false },
	}
	for k, v in pairs(opts.config or {}) do config[k] = v end
	local w = setmetatable({
		t = 0,
		dt = opts.dt or 100,
		config = config,
		host = { pos = copy(opts.pos or { x = 0, y = 0, z = 0 }), dead = false },
		speed = opts.speed or 5,
		reach = opts.reach or 2,
		search_range = opts.search_range or 50,
		has_io = opts.io ~= false,
		blocked = false,
		objects = {},
		invalid = {},
		inventory = {},
		action = nil,
		schedule = {},
		calls = {},
		log = {},
		errors = {},
		stopped = false,
	}, Sim)
	for _, o in ipairs(opts.objects or {}) do w:add(o) end
	Sim.last = w
	return w
end

function Sim:add(o)
	o.pos = copy(o.pos)
	self.objects[o.id] = o
end

function Sim:dist(a, b)
	local x, y, z = b.x - a.x, b.y - a.y, b.z - a.z
	return math.sqrt(x * x + y * y + z * z)
end

-- Move o personagem em direcao a dest; true quando fica a stop_dist ou menos.
function Sim:step_towards(dest, dt, stop_dist)
	local p = self.host.pos
	local dx, dz = dest.x - p.x, dest.z - p.z
	local d = math.sqrt(dx * dx + dz * dz)
	stop_dist = stop_dist or 0.5
	if d <= stop_dist then return true end
	local step = self.speed * dt / 1000
	if step >= d - stop_dist then
		local k = (d - stop_dist) / d
		p.x, p.z = p.x + dx * k, p.z + dz * k
		return true
	end
	p.x, p.z = p.x + dx / d * step, p.z + dz / d * step
	return false
end

function Sim:count(name)
	local n = 0
	for _, c in ipairs(self.calls) do
		if c == name then n = n + 1 end
	end
	return n
end

function Sim:has_log(pattern)
	for _, line in ipairs(self.log) do
		if string.find(line, pattern) then return true end
	end
	return false
end

function Sim:at(t, fn)
	table.insert(self.schedule, { t = t, fn = fn })
end

function Sim:hurt_at(t, attacker)
	self:at(t, function() AIManager:OnEvent(EVENT_BEHURT, attacker) end)
end

function Sim:die_at(t)
	self:at(t, function(w) w.host.dead = true end)
end

function Sim:api()
	local w = self
	local impl = {
		GetConfigData = function() return w.config end,
		GetPos = function() return copy(w.host.pos) end,
		GetHostOrigPos = function() return copy(w.orig_pos) end,
		GetObjectPos = function(id)
			local o = w.objects[id]
			return o and copy(o.pos) or nil
		end,
		SearchTarget = function()
			local best, best_d
			local pick = w.config.autopick or 0
			for id, o in pairs(w.objects) do
				local d = w:dist(w.host.pos, o.pos)
				local allowed = not is_matter(id) or (pick ~= 0 and (pick ~= 2 or o.tid == MONEY_TID))
				if allowed and not w.invalid[id] and d <= w.search_range and (best_d == nil or d < best_d) then
					best, best_d = o, d
				end
			end
			if best then return best.id, best.tid end
			return 0, 0
		end,
		SetInvalidObject = function(id) w.invalid[id] = true end,
		MatterCanPickup = function(id)
			local o = w.objects[id]
			return o ~= nil and o.pickable ~= false
		end,
		IsDead = function() return w.host.dead end,
		HaveAction = function() return w.action ~= nil end,
		CancelAction = function() w.action = nil end,
		MoveTo = function(x, z) w.action = { kind = "move", dest = { x = x, y = w.host.pos.y, z = z } } end,
		Pickup = function(id)
			if w.objects[id] then w.action = { kind = "pickup", id = id, stage = "trace" } end
		end,
		StopPolicy = function()
			w.stopped = true
			AIManager:ChangePolicy(nil)
		end,
		GetItemCount = function(_, tid) return w.inventory[tid] or 0 end,
		GetItemIndex = function(_, tid) return (w.inventory[tid] or 0) > 0 and 0 or -1 end,
	}
	local api = {}
	for _, name in ipairs(API_NAMES) do
		local fn = impl[name]
		api[name] = function(...)
			table.insert(w.calls, name)
			if not fn then error("PlayerAPI." .. name .. " nao simulado") end
			return fn(...)
		end
	end
	return api
end

local function fake_io(w)
	return {
		open = function(path)
			w.log_path = path
			local parts = {}
			return {
				write = function(_, ...)
					for i = 1, select("#", ...) do table.insert(parts, tostring((select(i, ...)))) end
				end,
				close = function()
					for line in string.gmatch(table.concat(parts), "([^\r\n]*)\r?\n") do
						table.insert(w.log, line)
					end
				end,
			}
		end,
	}
end

-- Carrega o AIManager do cliente (ref/) e a policy, e liga a policy pelo nome fixo do exe.
function Sim:start(policy_file)
	PlayerAPI = self:api()
	io = self.has_io and fake_io(self) or nil
	for _, f in ipairs({ "aimanager.lua", "constant.lua", "utility.lua" }) do dofile(REF .. f) end
	dofile(policy_file)
	self.orig_pos = copy(self.host.pos)
	AIManager:ChangePolicy("AutoKillMonster")
	return self
end

function Sim:advance(dt)
	local a = self.action
	if not a then return end
	if a.kind == "move" then
		if self:step_towards(a.dest, dt) then self.action = nil end
		return
	end
	local o = self.objects[a.id]
	if not o then
		self.action = nil
	elseif a.stage == "trace" then
		if o.reachable ~= false and self:step_towards(o.pos, dt, self.reach) then
			a.stage, a.left = "gather", o.gather_ms or 3000
		end
	else
		a.left = a.left - dt
		if a.left <= 0 then
			self.action = nil
			if not self.blocked then
				local tid = o.yield_tid or o.tid
				self.inventory[tid] = (self.inventory[tid] or 0) + (o.yield_n or 1)
				self.objects[o.id] = nil
			end
		end
	end
end

-- Roda ticks de dt ms ate StopPolicy ou max_ms.
function Sim:run(max_ms)
	max_ms = max_ms or 120000
	while not self.stopped and self.t < max_ms do
		for i = table.getn(self.schedule), 1, -1 do
			local ev = self.schedule[i]
			if ev.t <= self.t then
				table.remove(self.schedule, i)
				ev.fn(self)
			end
		end
		if self.stopped then break end
		AIManager:OnTick(self.dt)
		self:advance(self.dt)
		self.t = self.t + self.dt
	end
	io = REAL_IO
	return self
end

return Sim
