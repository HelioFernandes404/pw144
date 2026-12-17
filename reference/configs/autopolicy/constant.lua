---------------------------------------------------------------------
-- 本文件定义了脚本中所需的常量
-- CREATED BY: Shizhenhua, 2013/8/23
---------------------------------------------------------------------

-- 职业
PROF_WARRIOR	= 0		-- 武侠
PROF_MAGE		= 1		-- 法师
PROF_MONK 		= 2		-- 巫师
PROF_HAG		= 3		-- 妖精
PROF_ORC 		= 4		-- 妖兽
PROF_GHOST		= 5		-- 刺客
PROF_ARCHOR		= 6		-- 羽芒
PROF_ANGEL		= 7		-- 羽灵
PROF_JIANLING	= 8		-- 剑灵
PROF_MEILING	= 9		-- 魅灵
PROFESSION_STR = { "武侠", "法师", "巫师", "妖精", "妖兽", "刺客", "羽芒", "羽灵", "剑灵", "魅灵" }

-- 性别
GENDER_MALE		= 0		-- 男
GENDER_FEMALE	= 1		-- 女
GENDER_STR = { "男", "女" }

-- 包裹类型
PACK_INVENTORY = 0
PACK_EQUIPMENT = 1
PACK_TASKINVENTORY = 2

-- 玩家当前行为
ACTION_IDLE = 0
ACTION_MOVE = 1
ACTION_CASTSKILL = 2
ACTION_USEITEM = 3
ACTION_PICKUP = 4

-- 捡取选项
PICKUP_NONE = 0
PICKUP_ALLITEM = 1
PICKUP_ONLYMONEY = 2

-- 系统事件
EVENT_BEHURT = 1			-- 被攻击
EVENT_SKILLINTERRUPT = 2	-- 技能被中断
EVENT_RETURNTOWNOK = 3		-- 回城术施放成功
EVENT_CONFIGCHANGED = 4		-- 配置数据发生改变
