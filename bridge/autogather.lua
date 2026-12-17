-- Lua 5.1, AUILuaDialog. Pontos observados na Floresta das Canções.
Win_AutoGather = {}
local win = Win_AutoGather
local radius, running, last = 15, false, ""
local APPROACH = 2.5          -- m: distância mínima para disparar Pickup
local failed, st = {}, {}     -- falhas por nó (chave) e estado da coleta atual
local active, started, resume, count = nil, 0, 0, 0
local moving, movedAt, route = nil, 0, false
local progress, px, pz
local remote, session, step, finished = nil, "", 1, ""
local boot = os.time()
local offset, tail, blocked = 0, "", false
local captchaVisible, captchaSeen, captchaClosedAt, captchaPunished = false, false, 0, false
local captchaRespSeq, captchaRespPhase, captchaRespAt = 0, 0, 0
local function safe()
    local visible = DlgApi.IsDialogShow("Win_TC144CaptchaMina") == true
    captchaVisible = visible
    if visible then
        captchaSeen = true
        blocked = true
    end
    local f = io.open("logs/EC.log", "rb")
    if not f then return not blocked end
    local size = f:seek("end")
    if not size or size < offset or not f:seek("set", offset) then
        f:close()
        blocked = true
        return false
    end
    local text = tail .. (f:read("*a") or ""):lower()
    offset = f:seek()
    f:close()
    tail = text:sub(-24)
    if text:find("tc144 captchamina:", 1, true) then
        blocked = true
        if text:find("punished", 1, true) then captchaPunished = true end
    end
    return not blocked
end
local nodes = {
    {0xc010193b, "Herb", "Agerato", 2342, -3059},
    {0xc010193c, "Ore", "Cascalho", 2332, -3063},
    {0xc010193d, "Herb", "Nectar", 2335, -3062},
    {0xc01018f9, "Ore", "Cascalho", 2400, -3088},
    {0xc01018fa, "Wood", "Raiz Seca", 2408, -3099},
    {0xc01018fb, "Herb", "Euforbio", 2408, -3111},
    {0xc01018fc, "Herb", "Erva Emenagoga", 2330, -3122},
    {0xc01018fd, "Ore", "Ferro", 2344, -3131},
    {0xc01018fe, "Ore", "Carvao", 2337, -3130},
    {0xc01018ff, "Wood", "Raiz Seca", 2415, -3045},
    {0xc0101900, "Ore", "Ferro", 2409, -3032},
    {0xc0101901, "Herb", "Nectar", 2395, -3048},
    {0xc0101902, "Herb", "Euforbio", 2406, -3049},
    {0xc0101909, "Ore", "Cascalho", 2341, -2984},
    {0xc010190a, "Herb", "Erva Emenagoga", 2328, -2981}
}

local function log(text)
    local f = io.open("logs/autogather-ui.log", "a")
    if f then f:write(os.date("%H:%M:%S "), text, "\n"); f:close() end
end

local function status(text)
    if last == text then return end
    last = text
    log(text)
end

-- Ponte do CaptchaMina: publica estado/teclado e executa ações do app externo.
local function captchaStep(now)
    local visible = DlgApi.IsDialogShow("Win_TC144CaptchaMina") == true
    captchaVisible = visible
    if visible then
        captchaSeen = true
        captchaClosedAt = 0
        blocked = true
    elseif captchaSeen and not captchaPunished then
        if captchaClosedAt == 0 then captchaClosedAt = now end
        if now - captchaClosedAt >= 3 then
            local f = io.open("logs/EC.log", "rb")
            local recente = ""
            if f then
                local sz = f:seek("end")
                if sz then
                    f:seek("set", math.max(0, sz - 4096))
                    recente = (f:read("*a") or ""):lower()
                end
                f:close()
            end
            if recente:find("tc144 captchamina:", 1, true) and recente:find("punished", 1, true) then
                captchaPunished = true
                log("CaptchaMina punido pelo servidor")
            else
                blocked = false
                captchaSeen = false
                captchaClosedAt = 0
                tail = ""
                local lf = io.open("logs/EC.log", "rb")
                if lf then offset = lf:seek("end") or offset; lf:close() end
                log("CaptchaMina encerrado")
            end
        end
    end
    local ef = io.open("logs/captchamina.estado", "w")
    if ef then
        ef:write(string.format("%d %d %d\n", now, visible and 1 or 0, blocked and 1 or 0))
        ef:close()
    end
    if visible then
        -- Rótulos do teclado (mapeamento char -> Btn_TeclaNN) e geometria dos botões.
        local kf = io.open("logs/captchamina.teclado", "w")
        if kf then
            local okall = true
            local parts = {}
            for i = 0, 35 do
                local nome = string.format("Btn_Tecla%02d", i)
                local ok, txt = pcall(DlgApi.GetItemText, "Win_TC144CaptchaMina", nome)
                if ok and type(txt) == "string" then
                    local ch = txt:gsub("%s+", ""):upper():sub(1, 1)
                    if #ch == 1 and ch:match("[A-Z0-9]") then
                        parts[#parts + 1] = tostring(i) .. "=" .. ch
                    else
                        okall = false; break
                    end
                else
                    okall = false; break
                end
            end
            if okall then kf:write(table.concat(parts, " "), "\n") end
            kf:close()
        end
        -- Geometria crua (GetItemRect/GetItemText/GetWindowRect/GetWindowScale).
        -- GetItemRect devolve UMA tabela (retângulo); aqui despejamos os campos.
        local gf = io.open("logs/captchamina.geom", "w")
        if gf then
            local ok, a, b, c, d = pcall(DlgApi.GetWindowRect, "Win_TC144CaptchaMina")
            gf:write("win", " ", ok and "1" or "0", " ", tostring(a), " ", tostring(b), " ", tostring(c), " ", tostring(d), "\n")
            local sok, s1, s2 = pcall(DlgApi.GetWindowScale, "Win_TC144CaptchaMina")
            gf:write("scale", " ", sok and "1" or "0", " ", tostring(s1), " ", tostring(s2), "\n")
            local nomes = {}
            for i = 0, 35 do nomes[#nomes + 1] = string.format("Btn_Tecla%02d", i) end
            nomes[#nomes + 1] = "Btn_Confirmar"
            nomes[#nomes + 1] = "Btn_Trocar"
            nomes[#nomes + 1] = "Btn_Apagar"
            for _, nome in ipairs(nomes) do
                local rok, r = pcall(DlgApi.GetItemRect, "Win_TC144CaptchaMina", nome)
                local tok, txt = pcall(DlgApi.GetItemText, "Win_TC144CaptchaMina", nome)
                gf:write("item", " ", nome, " ", (rok and type(r) == "table") and "1" or "0")
                if rok and type(r) == "table" then
                    for i = 1, 4 do gf:write(" ", tostring(r[i])) end
                    local extras = {}
                    for k, v in pairs(r) do
                        if type(k) == "string" then extras[#extras + 1] = k .. "=" .. tostring(v) end
                    end
                    table.sort(extras)
                    for _, e in ipairs(extras) do gf:write(" ", e) end
                end
                gf:write(" ", (tok and txt ~= nil) and tostring(txt) or "", "\n")
            end
            gf:close()
        end
        -- Resposta via função do client: SetItemText no EDIT e OnCommand("confirmar").
        if captchaRespPhase == 1 and now > captchaRespAt then
            local ok = pcall(DlgApi.OnCommand, "Win_TC144CaptchaMina", "confirmar")
            local okr, lido = pcall(DlgApi.GetItemText, "Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta")
            log("CaptchaMina confirmar via client" .. (ok and "" or " erro") .. " lido=" .. tostring(lido))
            captchaRespPhase = 0
        elseif captchaRespPhase == 0 then
            local rf = io.open("logs/captchamina.resposta", "r")
            local rdata = rf and rf:read(1024) or ""
            if rf then rf:close() end
            local rstamp, rseq, rcod = rdata:match("^(%d+) (%d+) ([A-Z0-9]+)%s*$")
            rstamp, rseq = tonumber(rstamp), tonumber(rseq)
            if rstamp and rseq and rseq > captchaRespSeq and now - rstamp >= 0 and now - rstamp <= 8 then
                local ok = pcall(DlgApi.SetItemText, "Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta", rcod)
                local okr, lido = pcall(DlgApi.GetItemText, "Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta")
                log("CaptchaMina SetItemText (" .. rcod .. ")" .. (ok and "" or " erro") .. " lido=" .. tostring(lido))
                captchaRespSeq = rseq
                captchaRespPhase = 1
                captchaRespAt = now
            end
        end
    elseif captchaRespPhase ~= 0 then
        captchaRespPhase = 0
    end
end

local function stop(reason)
    local walking = moving
    remote = nil
    running = false
    active = nil
    moving = nil
    status(reason)
    if walking and not blocked then
        pcall(DlgApi.OnCommand, "Win_AutoMove", "Stop")
    end
end

local function valid(p)
    return type(p) == "table" and type(p.x) == "number" and type(p.y) == "number"
        and type(p.z) == "number" and (p.x ~= 0 or p.y ~= 0 or p.z ~= 0)
end

-- Lista viva de nós (memória do cliente, publicada por autogather/externo/nos.py).
-- "<epoch>" e depois "<chave> <tid> <Ore|Herb|Wood> <x> <y> <z> <nome>" por linha.
-- As chaves mudam quando o servidor recria recursos; a tabela `nodes` é só fallback.
local liveNodes, liveAt, liveRead, liveMode = {}, 0, -1, nil
local function loadLive(now)
    if liveRead == now then return liveNodes, liveAt end
    liveRead = now
    local list, stamp = {}, 0
    local f = io.open("logs/trilha.nos", "r")
    if f then
        local t = tonumber(f:read("*l") or "")
        if t and now - t >= 0 and now - t <= 4 then
            stamp = t
            for line in f:lines() do
                local key, tid, kind, x, y, z, name = line:match(
                    "^(%d+) (%d+) (%a+) (%-?[%d%.]+) (%-?[%d%.]+) (%-?[%d%.]+) (.+)$")
                key, x, y, z = tonumber(key), tonumber(x), tonumber(y), tonumber(z)
                if key and x and y and z and (kind == "Ore" or kind == "Herb" or kind == "Wood")
                    and x >= 2002 and x <= 3026 and z >= -3504 and z <= -2480 and #list < 256 then
                    list[#list+1] = {key, kind, name, x, z, y, tonumber(tid)}
                end
            end
        end
        f:close()
    end
    liveNodes, liveAt = list, stamp
    local mode = stamp > 0 and "viva" or "catalogo"
    if mode ~= liveMode then
        liveMode = mode
        log(mode == "viva" and "Lista de nos: viva (memoria)" or "Lista de nos: catalogo fixo (nos.py parado?)")
    end
    return liveNodes, liveAt
end

local function nearest()
    local me = PlayerAPI.GetPos()
    if not valid(me) then return nil, "Posicao indisponivel" end
    local list, stamp = loadLive(os.time())
    local dynamic = stamp > 0
    if not dynamic then list = nodes end
    local tol = dynamic and 9 or 225   -- viva: posição exata; catálogo: área ~15 m
    local chosen = remote and (remote.Ore or remote.Herb or remote.Wood) or false
    local best, distance = nil, radius
    for _, node in ipairs(list) do
        if remote and remote[node[2]] then
            local pos = PlayerAPI.GetObjectPos(node[1] - 4294967296)
            if (failed[node[1]] or 0) < 2 and valid(pos) and (pos.x-node[4])^2 + (pos.z-node[5])^2 < tol then
                local d = math.sqrt((me.x-pos.x)^2 + (me.y-pos.y)^2 + (me.z-pos.z)^2)
                if d <= distance then best, distance = node, d end
            end
        end
    end
    if not chosen then return nil, "Selecione um material", route end
    if not best then return nil, "Sem recurso no raio", true end
    return best, string.format("%s: %.1f m", best[3], distance)
end

-- Só aceita coordenadas do catálogo local. A ponte transporta dados, nunca código.
local function follow(now)
    if remote then
        local pt = remote[step]
        local me = PlayerAPI.GetPos()
        local dx, dz = pt[1]-me.x, pt[2]-me.z
        if dx*dx+dz*dz <= 9 then
            moving = nil
            if step == #remote then return stop("Rota concluida") end
            step = step+1
            return
        end
        if dx*dx+dz*dz > 1200^2 then return stop("Fora da regiao") end
        if moving == step then
            if (me.x-px)^2+(me.z-pz)^2 > 1 then
                progress, px, pz = now, me.x, me.z
            elseif now-progress >= 10 then return stop("Navegador sem progresso") end
            return
        end
        moving, progress, px, pz = step, now, me.x, me.z
        status("Navegador: "..step.."/"..#remote)
        PlayerAPI.MoveTo(pt[1],pt[2],me.y)
        return
    end
    local f = io.open("logs/rota-destino.txt", "r")
    if not f then return stop("Monitor indisponivel") end
    local line = f:read(64) or ""
    f:close()
    local stamp, x, z = line:match("^(%d+) (%d%d%d) (%d%d%d)%s*$")
    if not stamp or now-tonumber(stamp) < 0 or now-tonumber(stamp) > 7 then
        return stop("Rota desatualizada")
    end
    local key = x..","..z
    for _, node in ipairs(nodes) do
        local a, b = node[4], node[5]
        if 400+math.floor(a/10) == tonumber(x) and 550+math.ceil(b/10) == tonumber(z) then
            local me = PlayerAPI.GetPos()
            if not valid(me) or (me.x-a)^2+(me.z-b)^2 > 220^2 then
                return stop("Fora da regiao")
            end
            if 400+math.floor(me.x/10) == tonumber(x) and 550+math.ceil(me.z/10) == tonumber(z) then
                moving = nil
                return status("No destino "..key)
            end
            if moving == key then
                if now-movedAt > 65 then return stop("Tempo esgotado na rota") end
                if (me.x-px)^2+(me.z-pz)^2 > 1 then
                    progress, px, pz = now, me.x, me.z
                elseif now-progress >= 10 then
                    return stop("Navegador sem progresso")
                end
                return
            end
            if not safe() then return stop("Bloqueado: verifique o jogo") end
            moving, movedAt = key, now
            progress, px, pz = now, me.x, me.z
            status("Navegador: "..key)
            local pos = PlayerAPI.GetObjectPos(node[1]-4294967296)
            local altura = valid(pos) and pos.y or me.y
            PlayerAPI.MoveTo(a, b, altura)
            return
        end
    end
    stop("Destino desconhecido")
end

function win:Init()
    log("Ponte iniciada")
    return true
end
function win:IsTick() return true end
function win:IsRender() return false end
function win:Release() running = false end
function win:HideDialog() stop("Parado") end
-- A interface visível foi removida; o controle externo usa logs/trilha.cmd.
function win:OnEventMap(cmd)
    return false
end

-- Falha: nó sem coleta confirmada. Dois fracassos = nó descartado nesta rota.
local function fail(now, reason)
    local node = active
    failed[node[1]] = (failed[node[1]] or 0) + 1
    log(string.format("Falha %d/2 %s: %s", failed[node[1]], node[3], reason))
    active, st, resume = nil, {}, now + 1
    status("Falhou: "..node[3])
end

-- Sucesso: ação de coleta observada, nó removido perto do personagem.
local function done(now)
    local node = active
    count = count + 1
    active, st, resume = nil, {}, now + 1
    status("Coletado: "..node[3].." (total "..count..")")
end

local nextCheck = 0
local function tick()
    local now = os.time()
    if now < nextCheck then return end
    nextCheck = now + 1
    if not safe() then return stop("Bloqueado: verifique o jogo") end
    if PlayerAPI.IsDead() then return stop("Personagem morto") end
    if active then
        local id = active[1]-4294967296
        local pos = PlayerAPI.GetObjectPos(id)
        local me = PlayerAPI.GetPos()
        local gone = not valid(pos)
        local busy = PlayerAPI.HaveAction()
        if not gone and valid(me) then
            st.dist = math.sqrt((me.x-pos.x)^2 + (me.y-pos.y)^2 + (me.z-pos.z)^2)
        end
        if st.phase == "approach" then
            if gone then return fail(now, "alvo sumiu antes da coleta") end
            if not valid(me) then return end
            local d2 = (me.x-pos.x)^2 + (me.z-pos.z)^2
            if d2 <= APPROACH^2 then
                -- Só dispara Pickup perto do nó (Pickup a 12 m não coletava).
                -- A API exige (id, tid); catálogo fixo não tem tid (0 → checagem pulada).
                local ok, pode = pcall(PlayerAPI.MatterCanPickup, id, active[7] or 0)
                -- Só diagnóstico: MatterCanPickup(id, tid) deu false para nós válidos.
                if ok and pode == false and not st.warned then st.warned = true; log("MatterCanPickup=false (ignorado): "..active[3]) end
                PlayerAPI.Pickup(id, 1)
                st.phase, st.since, st.seen = "gather", now, false
                log(string.format("Pickup %s a %.1f m", active[3], math.sqrt(d2)))
                return status("Coletando: "..active[3])
            end
            if now - st.since > 25 then
                return fail(now, string.format("nao chegou (%.1f m)", math.sqrt(d2)))
            end
            if now >= st.nextMove then  -- busy pode ficar preso em true
                st.nextMove = now + 3
                PlayerAPI.MoveTo(pos.x, pos.z, pos.y)
            end
            return
        end
        -- Fase gather: só confirma coleta com ação observada + nó removido perto.
        if busy then st.seen = true end
        if gone then
            -- HaveAction() pode seguir true após a coleta (ação ociosa); não esperar.
            if not st.seen then return fail(now, "sumiu sem acao de coleta") end
            if (st.dist or 99) > 6 then return fail(now, "sumiu longe (stream?)") end
            return done(now)
        end
        if not st.seen and not busy and now - st.since >= 3 then
            return fail(now, "coleta nao iniciou (recusada?)")
        end
        if now - st.since >= 25 then return fail(now, "tempo esgotado") end
        return
    end
    if now < resume then return end
    local target, text, empty = nearest()
    if route and not remote then return stop("Parado") end
    if empty and route then return follow(now) end
    if not target then return stop(text.." ("..count..")") end
    if not safe() then return stop("Bloqueado: verifique o jogo") end
    if moving then
        DlgApi.OnCommand("Win_AutoMove", "Stop")
        moving = nil
        return status("Parando para coletar")
    end
    started, active = now, target
    st = {phase = "approach", since = now, seen = false, nextMove = 0}
    status("Aproximando: "..text)
    PlayerAPI.MoveTo(target[4], target[5], target[6] or PlayerAPI.GetPos().y)
end
local reported = 0
local function command(now)
    local f = io.open("logs/trilha.cmd","r")
    local data = f and f:read(2048) or ""
    if f then f:close() end
    local stamp,id,r,flags,points = data:match("^(%d+) (%d+) (%d+) ([01][01][01]) (.+)$")
    stamp, r = tonumber(stamp), tonumber(r)
    if not stamp or stamp < boot or now-stamp < 0 or now-stamp > 4 or r<5 or r>30 then
        if remote then stop("Parado") end
        return
    end
    if session == id or running then return end
    local plan = {Ore=flags:sub(1,1)=="1", Herb=flags:sub(2,2)=="1", Wood=flags:sub(3,3)=="1"}
    for pair in points:gmatch("%S+") do
        local x,z = pair:match("^(%d+),(-%d+)$")
        x,z = tonumber(x),tonumber(z)
        if not x or x<2002 or x>3026 or z< -3504 or z> -2480 or #plan>=64 then return end
        plan[#plan+1]={x,z}
    end
    if #plan==0 then return end
    -- Nunca reinicia (nem limpa o estado do desafio) com o CaptchaMina aberto.
    if DlgApi.IsDialogShow("Win_TC144CaptchaMina") == true then return end
    -- Novo Iniciar: recomeça a leitura do log e limpa o estado do desafio.
    blocked, tail, captchaSeen, captchaClosedAt, captchaPunished = false, "", false, 0, false
    local logf = io.open("logs/EC.log", "rb")
    if logf then offset = logf:seek("end") or offset; logf:close() end
    remote, session, step, radius, count = plan, id, 1, r, 0
    failed, st, active = {}, {}, nil
    route, running = true, true
    status("Procurando...")
end

local function publish(now,me)
    local f = io.open("logs/trilha.tsv","w")
    if not f then return end
    f:write(string.format("%d\t%.2f\t%.2f\t%s\t%d\t%d\t%d\t%s\n",
        now,me.x,me.z,session,remote and 1 or 0,step,count,last~="" and last or "Parado"))
    local list, stamp = loadLive(now)
    for _,node in ipairs(nodes) do
        local p = PlayerAPI.GetObjectPos(node[1]-4294967296)
        local live = valid(p) and (p.x-node[4])^2+(p.z-node[5])^2<225
        local lx, lz = live and p.x or node[4], live and p.z or node[5]
        if not live and stamp > 0 then
            -- Catálogo morto: marca vivo se houver nó do mesmo tipo na mesma área.
            for _, d in ipairs(list) do
                if d[2] == node[2] and (d[4]-node[4])^2 + (d[5]-node[5])^2 < 225 then
                    live, lx, lz = true, d[4], d[5]
                    break
                end
            end
        end
        f:write(string.format("%s\t%s\t%.2f\t%.2f\t%d\n",node[2],node[3],lx,lz,live and 1 or 0))
    end
    f:close()
end
local function update()
    local now = os.time()
    if now ~= reported then
        reported = now
        captchaStep(now)
        local me = PlayerAPI.GetPos()
        if valid(me) then
            command(now)
            publish(now,me)
            local f = io.open("logs/rota-pos.txt", "w")
            if f then
                local state = blocked and "bloqueado" or active and "coleta" or moving and "rota"
                    or running and "busca" or "parado"
                f:write(string.format("%d %.3f %.3f %s\n", now, me.x, me.z, state))
                f:close()
            end
        end
    end
    if not running then return end
    tick()
end
function win:Tick()
    local ok, err = pcall(update)
    if not ok then stop("Erro de leitura"); log(tostring(err)) end
end
