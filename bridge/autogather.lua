-- Lua Bridge (interim executor, replaced by the Payload in 0.2). Lua 5.1 inside the Client
-- (AUILuaDialog "Win_AutoGather", 1x1 off screen). It holds no logic: the Daemon decides,
-- this script only executes numbered commands with Client functions and reports back.
-- Protocol: docs/protocol/bridge.md.
--   logs/bridge.cmd    (Daemon -> Bridge) "v1" then "<seq>\t<epoch>\t<verb>\t<args...>"
--   logs/bridge.state  (Bridge -> Daemon) "v1\t<epoch>\t<challenge 0|1>\t<last seq>\t<error>"
Win_AutoGather = {}
local win = Win_AutoGather

local CHALLENGE_DIALOG = "Win_TC144CaptchaMina"
local MAX_AGE_S = 10          -- commands older than this are dropped
local READ_EVERY_S = 0.2
local STATE_EVERY_S = 0.5

local lastSeq = 0             -- last command executed (or dropped)
local lastError = ""
local queue = {}
local nextRead, nextState = 0, 0

local function now()
    return os.clock()
end

local function split(line)
    local out = {}
    for cell in string.gmatch(line, "[^\t]+") do
        out[#out + 1] = cell
    end
    return out
end

local function readCommands()
    local f = io.open("logs/bridge.cmd", "r")
    if not f then return end
    local text = f:read("*a") or ""
    f:close()
    local header = true
    for line in string.gmatch(text, "[^\n]+") do
        if header then
            if line ~= "v1" then return end
            header = false
        else
            local c = split(line)
            local seq = tonumber(c[1])
            if seq and seq > lastSeq then
                local queued = false
                for _, q in ipairs(queue) do
                    if q.seq == seq then queued = true end
                end
                if not queued then
                    queue[#queue + 1] = {
                        seq = seq, epoch = tonumber(c[2]) or 0, verb = c[3], a = c[4], b = c[5], c = c[6],
                    }
                end
            end
        end
    end
    table.sort(queue, function(x, y) return x.seq < y.seq end)
end

local function execute(cmd)
    local v = cmd.verb
    if v == "moveto" then
        PlayerAPI.MoveTo(tonumber(cmd.a), tonumber(cmd.b), tonumber(cmd.c))
    elseif v == "gather" then
        -- Pickup(id, 1): arity fixed by the pickup_arity patch (re/notes/pickup-arity.md).
        PlayerAPI.Pickup(tonumber(cmd.a), 1)
    elseif v == "stop" then
        DlgApi.OnCommand("Win_AutoMove", "Stop")
    elseif v == "settext" then
        DlgApi.SetItemText(cmd.a, cmd.b, cmd.c or "")
    elseif v == "command" then
        DlgApi.OnCommand(cmd.a, cmd.b)
    else
        error("unknown verb " .. tostring(v))
    end
end

-- One command per Tick: SetItemText and OnCommand must not run in the same frame.
local function runOne()
    local cmd = table.remove(queue, 1)
    if not cmd then return end
    lastSeq = cmd.seq
    if math.abs(os.time() - cmd.epoch) > MAX_AGE_S then
        lastError = "stale " .. tostring(cmd.seq)
        return
    end
    local ok, err = pcall(execute, cmd)
    if not ok then
        lastError = tostring(cmd.verb) .. ": " .. string.gsub(tostring(err), "[\t\n]", " ")
    end
end

local function writeState()
    local visible = DlgApi.IsDialogShow(CHALLENGE_DIALOG) == true
    local f = io.open("logs/bridge.state", "w")
    if not f then return end
    f:write(string.format("v1\t%d\t%d\t%.0f\t%s\n", os.time(), visible and 1 or 0, lastSeq, lastError))
    f:close()
end

function win:Init()
    -- Commands written before this Client started are not ours to run.
    lastSeq = 0
    readCommands()
    for _, q in ipairs(queue) do
        if q.seq > lastSeq then lastSeq = q.seq end
    end
    queue = {}
    return true
end

function win:IsTick() return true end
function win:IsRender() return false end
function win:Release() end
function win:HideDialog() end
function win:OnEventMap() return false end

function win:Tick()
    local t = now()
    if t >= nextRead then
        nextRead = t + READ_EVERY_S
        local ok, err = pcall(readCommands)
        if not ok then lastError = "read: " .. tostring(err) end
    end
    runOne()
    if t >= nextState then
        nextState = t + STATE_EVERY_S
        pcall(writeState)
    end
end
