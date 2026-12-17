---------------------------------------------------------------------
-- 本文件定义了一个策略管理器，负责脚本和客户端程序的交互
-- CREATED BY: Shizhenhua, 2013/8/20
---------------------------------------------------------------------


---------------------------------------------------------------------
-- 状态基类

State = { policy = {} }

function State:new(policy, data)
	local inst = CreateObj(self, data)
	inst.policy = policy	-- 所属的策略对象
	return inst
end

function State:OnEnter() end
function State:OnLeave() end
function State:OnTick(deltatime) end

---------------------------------------------------------------------
-- 策略基类

PolicyBase = { stateMap = {}, eventMap = {}, cur_state = -1 }

-- 创建一个具体的策略
function PolicyBase:new(data)
	local inst = CreateObj(self, data)
	return inst
end

function PolicyBase:Init() end					-- 初始化策略对象
function PolicyBase:OnEnter() end				-- 进入该策略
function PolicyBase:OnLeave() end				-- 退出该策略

-- 更新策略逻辑
function PolicyBase:OnTick(deltatime)
	local stateHandler = self.stateMap[self.cur_state]
	if stateHandler then
		stateHandler:OnTick(deltatime)
	end
end

-- 注册状态
function PolicyBase:RegisterState(state, stateObj)
	if state and stateObj then
		self.stateMap[state] = stateObj
	end
end

-- 注销状态
function PolicyBase:UnregisterState(state)
	if self.stateMap[state] then
		self.stateMap[state] = nil
	end
end

-- 改变状态
function PolicyBase:ChangeState(newState)
	if self.cur_state == newState then return false end

	local state1 = self.stateMap[self.cur_state]
	local state2 = self.stateMap[newState]
	if state1 then state1:OnLeave() end
	if state2 then state2:OnEnter() end
	self.cur_state = newState
	return true
end

-- 注册事件
function PolicyBase:RegisterEvent(event, eventObj)
	if event and eventObj then
		self.eventMap[event] = eventObj
	end
end

-- 注销事件
function PolicyBase:UnregisterEvent(event)
	if self.eventMap[event] then
		self.eventMap[event] = nil
	end
end

-- 响应系统事件
function PolicyBase:OnEvent(event, arg1, arg2, arg3, arg4)
	local handler = self.eventMap[event]
	if handler == nil then return false end
	local ret = handler(self, arg1, arg2, arg3, arg4)
	if ret ~= nil then return ret
	else return true end
end


---------------------------------------------------------------------
-- 策略管理器

AIManager =
{
	policyMap = {},		-- 策略表
	curPolicy = nil,	-- 当前的策略
}

-- 注册策略创建函数
function AIManager:RegisterPolicy(policy, policyObj)
	if self.policyMap[policy] == nil then
		self.policyMap[policy] = policyObj
		self.policyMap[policy]:Init()	-- 初始化
	end
end

-- 响应玩家Tick
function AIManager:OnTick(deltatime)
	if self.curPolicy then
		return self.curPolicy:OnTick(deltatime)
	else
		return false
	end
end

-- 响应系统事件
function AIManager:OnEvent(event, arg1, arg2, arg3, arg4)
	if self.curPolicy then
		return self.curPolicy:OnEvent(event, arg1, arg2, arg3, arg4)
	else
		return false
	end
end

-- 玩家改变策略
function AIManager:ChangePolicy(name)
	local policyObj = self.policyMap[name]
	if policyObj ~= self.curPolicy then
		if self.curPolicy ~= nil then self.curPolicy:OnLeave() end
		self.curPolicy = policyObj
		if self.curPolicy ~= nil then self.curPolicy:OnEnter() end
		return true
	end

	return false
end

-- 获取指定策略对象
function AIManager:GetPolicy(name)
	return self.policyMap[name]
end

-- 获取当前策略对象
function AIManager:GetCurPolicy()
	return self.curPolicy
end

---------------------------------------------------------------------

-- 初始化随机数种子
math.randomseed(os.time())
