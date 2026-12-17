---------------------------------------------------------------------
-- 本文件定义了脚本中所需的实用功能
-- CREATED BY: Shizhenhua, 2013/8/24
---------------------------------------------------------------------


-- 拷贝表
function CopyTable(src)
	local inst = {}
	for k, v in pairs(src) do
		if type(v) == "table" then
			inst[k] = CopyTable(v)
		else
			inst[k] = v
		end
	end

	local mt = getmetatable(src)
	setmetatable(inst, mt)
	return inst
end

-- 从模板创建对象
function CreateObj(template, obj)
	local inst = obj or {}
	for k, v in pairs(template) do
		if not inst[k] and type(v) ~= "function" then
			if type(v) == "table" and v ~= template then
				inst[k] = CopyTable(v)
			end
		end
	end
	setmetatable(inst, template)
	template.__index = template
	return inst
end

---------------------------------------------------------------------
-- 一些实用函数

-- 测试整数 x 二进制表示方式中第 n 位（最右边为第 1 位）是否不为空
function test_bit(x, n)
	local t1 = x % math.pow(2, n)
	local t2 = t1 % math.pow(2, n-1)
	local t = t1 - t2
	return t ~= 0
end

-- 指定ID是一个玩家
function IsPlayerID(id)
	if id ~= 0 and not test_bit(id, 32) then
		return true
	else
		return false
	end
end

-- 指定ID是一个NPC
function IsNPCID(id)
	if id ~= 0 and test_bit(id, 32) and not test_bit(id, 31) then
		return true
	else
		return false
	end
end

-- 指定ID是一个物品
function IsMatterID(id)
	if id ~= 0 and test_bit(id, 32) and test_bit(id, 31) then
		return true
	else
		return false
	end
end

-- 指定物品TID是金币
function IsMoney(tid)
	return tid == 3044
end

-- 获取两个点的距离
function GetDistance(pos1, pos2)
	local x = pos2.x - pos1.x
	local y = pos2.y - pos1.y
	local z = pos2.z - pos1.z
	return math.sqrt(x * x + y * y + z * z)
end

---------------------------------------------------------------------
-- 定时器

Counter = { cnt = 0, period = 0 }

-- 创建一个定时器对象
function Counter:new()
	local inst = CreateObj(self)
	return inst
end

-- 时间是否到达
function Counter:IsFull()
	if self.cnt >= self.period then
		return true
	else
		return false
	end
end

-- 重置时间
function Counter:Reset(full)
	if full then
		self.cnt = self.period
	else
		self.cnt = 0
	end
end

-- 增加时间计数
function Counter:IncCounter(cnt)
	self.cnt = self.cnt + cnt
	if self.cnt >= self.period then
		return true
	else
		return false
	end
end

-- 减少时间计数
function Counter:DecCounter(cnt)
	if self.cnt <= cnt then
		self.cnt = 0
	else
		self.cnt = self.cnt - cnt
	end
end

-- 设置定时器的持续时间
function Counter:SetPeriod(cnt)
	self.period = cnt
end
