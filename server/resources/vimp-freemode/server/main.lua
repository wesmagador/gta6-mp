-- vimp-freemode (server): eventos automaticos e sob demanda do Modo Livre + Desafios Contra o Relogio.

local KVP_TT = 'vimp_freemode_tt_v1'
local AUTO_INTERVAL_S = 360 -- 6 minutos entre eventos automaticos
local ASKED_INTERVAL_S = 120 -- entre um evento e o proximo que um jogador pede
local TOP_KMH = 520.0 -- mais que isto nenhum veiculo terrestre anda

local spots = {
    { name = 'Vice Auto Customs',     x = -1618.1, y = 398.0,   z = 3.4  },
    { name = 'Salon Belle',           x = -1303.6, y = 819.0,   z = 6.6  },
    { name = 'Bump & Grind',          x = -1371.9, y = 786.6,   z = 4.6  },
    { name = 'The Vault',             x = -785.2,  y = 487.6,   z = 3.4  },
    { name = 'Riverbank Bar',         x = -1220.6, y = -125.6,  z = 2.2  },
    { name = 'Liquor Store',          x = -1293.1, y = -395.3,  z = 3.3  },
    { name = 'Bayside',               x = -436.6,  y = 1631.9,  z = 4.0  },
    { name = 'Electric Boulevard',    x = -372.3,  y = 1557.4,  z = 3.0  },
    { name = 'Peewees Belville',      x = -1390.3, y = 2868.3,  z = 11.2 },
    { name = 'Empowered Electronics', x = -1311.5, y = 2890.5,  z = 11.5 },
    { name = 'Vice Beach',            x = -2283.9, y = -5936.5, z = 2.9  },
    { name = 'The Rusty Anchor',      x = -2245.7, y = -5276.7, z = 3.6  },
}

local timeTrials = {
    {
        id = 'tt_vice_centro',
        name = 'Contra o Relogio: Vice Centro',
        parMs = 55000,
        points = {
            { x = -1618.1, y = 398.0, z = 3.4 },
            { x = -1303.6, y = 819.0, z = 6.6 },
            { x = -785.2,  y = 487.6, z = 3.4 },
            { x = -1293.1, y = -395.3, z = 3.3 },
        },
    },
    {
        id = 'tt_costa_vice',
        name = 'Contra o Relogio: Costa de Vice',
        parMs = 65000,
        points = {
            { x = -2283.9, y = -5936.5, z = 2.9 },
            { x = -2245.7, y = -5276.7, z = 3.6 },
            { x = -2283.9, y = -5936.5, z = 2.9 },
        },
    },
    {
        id = 'tt_leonida_norte',
        name = 'Contra o Relogio: Leonida Norte',
        parMs = 50000,
        points = {
            { x = -436.6,  y = 1631.9, z = 4.0 },
            { x = -372.3,  y = 1557.4, z = 3.0 },
            { x = -1390.3, y = 2868.3, z = 11.2 },
            { x = -1311.5, y = 2890.5, z = 11.5 },
        },
    },
}

local rotation = { 'rei', 'velocidade', 'checkpoints', 'carga', 'direcao', 'alvo', 'combate' }
local rotIdx = 0
local lastAutoAt = 0
local endedAt = nil
local active = nil
local ttRecords = {}
local activeTT = {} -- [src] = { trial, startMs, cp }

local function tell(src, text)
    if src == 0 then
        print('[eventos] ' .. tostring(text))
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'eventos', tostring(text) } })
    end
end

-- Onde o servidor ve o jogador: o que o jogo dele diz ter alcancado so vale se ele estiver la.
-- (A posicao chega um pouco atrasada: a 300 km/h sao uns 40 m.)
local LATE = 45.0
local function near(src, pt, radius)
    local ped = GetPlayerPed(src)
    if not pt or not ped or ped == 0 then return false end
    local c = GetEntityCoords(ped)
    if not c or (c.x == 0.0 and c.y == 0.0) then return false end
    local dx, dy = c.x - pt.x, c.y - pt.y
    return math.sqrt(dx * dx + dy * dy) <= radius + LATE
end

local function isAdmin(src, what)
    if src == 0 then return true end
    local ok, yes = pcall(IsPlayerAceAllowed, src, 'command.' .. what)
    return ok and yes == true
end

local function broadcast(text)
    print('[eventos] ' .. tostring(text))
    TriggerClientEvent('chat:addMessage', -1, { args = { 'eventos', tostring(text) } })
end

local function safeJsonDecode(raw)
    if type(raw) ~= 'string' or raw == '' then return nil end
    if type(json) ~= 'table' or type(json.decode) ~= 'function' then return nil end
    local ok, data = pcall(json.decode, raw)
    if ok and type(data) == 'table' then return data end
    return nil
end

local function safeJsonEncode(val)
    if type(json) ~= 'table' or type(json.encode) ~= 'function' then return nil end
    local ok, raw = pcall(json.encode, val)
    if ok and type(raw) == 'string' then return raw end
    return nil
end

local function loadTtRecords()
    if type(GetResourceKvpString) ~= 'function' then return end
    local ok, raw = pcall(GetResourceKvpString, KVP_TT)
    if ok then
        local dec = safeJsonDecode(raw)
        if type(dec) == 'table' then ttRecords = dec end
    end
end

local function saveTtRecords()
    if type(SetResourceKvp) ~= 'function' then return end
    local raw = safeJsonEncode(ttRecords)
    if raw then pcall(SetResourceKvp, KVP_TT, raw) end
end

local function fmtTime(ms)
    ms = math.max(0, math.floor(tonumber(ms) or 0))
    return ('%02d:%02d.%d'):format(ms // 60000, (ms % 60000) // 1000, (ms % 1000) // 100)
end

local function topScores(scores)
    local list = {}
    for id, val in pairs(scores or {}) do
        if GetPlayerName(id) then
            list[#list + 1] = { id = id, name = GetPlayerName(id), score = val }
        end
    end
    table.sort(list, function(a, b) return a.score > b.score end)
    return list
end

local function pickHost()
    local ids = GetPlayers()
    if #ids == 0 then return nil end
    return tonumber(ids[1])
end

local function syncEventState()
    if not active then
        TriggerClientEvent('vimp_fm:end', -1)
        return
    end
    local remaining = math.max(0, math.floor((active.endsAt - GetGameTimer()) / 1000))
    local board = topScores(active.scores)
    local top3 = {}
    for i = 1, math.min(3, #board) do
        top3[#top3 + 1] = { name = board[i].name, score = math.floor(board[i].score) }
    end
    TriggerClientEvent('vimp_fm:sync', -1, {
        kind = active.kind,
        title = active.title,
        objective = active.objective,
        remaining = remaining,
        zone = active.zone,
        dropoff = active.dropoff,
        carrier = active.carrier,
        checkpoints = active.checkpoints,
        host = active.host,
        top = top3,
        unit = active.unit or 'pts',
    })
end

local function endActiveEvent(silent)
    if not active then return end
    local ev = active
    active = nil
    endedAt = GetGameTimer()
    TriggerClientEvent('vimp_fm:end', -1)

    if silent then return end
    local board = topScores(ev.scores)
    if #board == 0 then
        broadcast(('Evento "%s" encerrado sem pontuacoes.'):format(ev.title))
        return
    end
    local prizes = {
        { cash = ev.prize1 or 25000, rp = ev.rp1 or 1200 },
        { cash = ev.prize2 or 15000, rp = ev.rp2 or 800  },
        { cash = ev.prize3 or 10000, rp = ev.rp3 or 500  },
    }
    local lines = {}
    for i = 1, math.min(3, #board) do
        local row = board[i]
        local p = prizes[i]
        TriggerEvent('vimp_online:reward', row.id, p.cash, p.rp, ev.category or 'freemode',
            ('%s (%do lugar)'):format(ev.title, i))
        lines[#lines + 1] = ('%do %s (%d %s)'):format(i, row.name, math.floor(row.score), ev.unit or 'pts')
    end
    broadcast(('FIM: %s! %s'):format(ev.title, table.concat(lines, ' | ')))
end

local function startEvent(kind)
    if active then endActiveEvent(true) end
    local now = GetGameTimer()
    local pickA = spots[math.random(1, #spots)]
    local pickB = spots[math.random(1, #spots)]
    if pickB.name == pickA.name then
        pickB = spots[(math.random(1, #spots - 1) % #spots) + 1]
    end

    if kind == 'rei' then
        active = {
            kind = 'rei', title = 'REI DO CASTELO', category = 'special',
            objective = 'Domine a area em ' .. pickA.name,
            zone = { x = pickA.x, y = pickA.y, z = pickA.z, r = 24.0 },
            endsAt = now + 150000, scores = {}, unit = 's',
            prize1 = 35000, rp1 = 1500, prize2 = 20000, rp2 = 900, prize3 = 12000, rp3 = 500,
        }
    elseif kind == 'velocidade' then
        active = {
            kind = 'velocidade', title = 'MAIOR VELOCIDADE', category = 'freemode',
            objective = 'Atinja a maior velocidade em veiculo terrestre!',
            endsAt = now + 120000, scores = {}, unit = 'km/h',
            prize1 = 25000, rp1 = 1200,
        }
    elseif kind == 'direcao' then
        active = {
            kind = 'direcao', title = 'DIRECAO PERIGOSA', category = 'freemode',
            objective = 'Dirija >= 105 km/h sem bater para manter o combo!',
            endsAt = now + 120000, scores = {}, unit = 'pts',
            prize1 = 25000, rp1 = 1200,
        }
    elseif kind == 'checkpoints' then
        local cps = {}
        for i, s in ipairs(spots) do
            cps[#cps + 1] = { id = i, x = s.x, y = s.y, z = s.z, taken = false }
        end
        active = {
            kind = 'checkpoints', title = 'DESAFIO DE CHECKPOINTS', category = 'freemode',
            objective = 'Colete o maximo de checkpoints pelo mapa!',
            checkpoints = cps,
            endsAt = now + 150000, scores = {}, unit = 'cp',
            prize1 = 25000, rp1 = 1200,
        }
    elseif kind == 'carga' then
        active = {
            kind = 'carga', title = 'DISPUTA DE CARGA', category = 'special',
            objective = ('Pegue a carga em %s e leve para %s'):format(pickA.name, pickB.name),
            zone = { x = pickA.x, y = pickA.y, z = pickA.z, r = 18.0 },
            dropoff = { x = pickB.x, y = pickB.y, z = pickB.z, r = 20.0 },
            carrier = nil,
            endsAt = now + 180000, scores = {}, unit = 'pts',
            prize1 = 40000, rp1 = 2000,
        }
    elseif kind == 'alvo' then
        active = {
            kind = 'alvo', title = 'CACA AO ALVO', category = 'special',
            objective = 'Elimine o alvo em fuga no mapa!',
            zone = { x = pickA.x, y = pickA.y, z = pickA.z, r = 20.0 },
            host = pickHost(),
            endsAt = now + 150000, scores = {}, unit = 'pts',
            prize1 = 35000, rp1 = 1800,
        }
    elseif kind == 'combate' then
        active = {
            kind = 'combate', title = 'ZONA QUENTE', category = 'special',
            objective = 'Sobreviva e dispute pontos em ' .. pickA.name,
            zone = { x = pickA.x, y = pickA.y, z = pickA.z, r = 32.0 },
            endsAt = now + 120000, scores = {}, unit = 'pts',
            prize1 = 30000, rp1 = 1500,
        }
    else
        return false
    end

    lastAutoAt = now
    active.startedAt = now
    broadcast(('EVENTO DO MODO LIVRE: %s! %s'):format(active.title, active.objective))
    syncEventState()
    return true
end

local function currentTimeTrial()
    local day = tonumber(os.date('%j')) or 0
    return timeTrials[(day % #timeTrials) + 1]
end

-- O que o servidor ve: a velocidade de cada um nos desafios de direcao, e os pontos do contra-relogio.
CreateThread(function()
    while true do
        Wait(250)
        if active and (active.kind == 'velocidade' or active.kind == 'direcao') then
            active.seen = active.seen or {}
            for _, pid in ipairs(GetPlayers()) do
                local src = tonumber(pid)
                local ped = GetPlayerPed(src)
                local veh = ped and ped ~= 0 and GetVehiclePedIsIn(ped, false) or 0
                if veh and veh ~= 0 then
                    local kmh = (tonumber(GetEntitySpeed(veh)) or 0.0) * 3.6
                    local seen = active.seen[src] or { top = 0.0, fast = 0 }
                    seen.top = math.max(seen.top, kmh)
                    if kmh >= 95.0 then seen.fast = seen.fast + 1 end
                    active.seen[src] = seen
                end
            end
        end
        for src, tt in pairs(activeTT) do
            local pt = tt.trial.points[tt.cp]
            if pt and near(src, pt, 20.0) then tt.cp = tt.cp + 1 end
        end
    end
end)

-- Loop principal (scheduler + countdown)
CreateThread(function()
    lastAutoAt = GetGameTimer()
    while true do
        Wait(1000)
        local now = GetGameTimer()
        if active then
            if now >= active.endsAt then
                endActiveEvent(false)
            else
                syncEventState()
            end
        elseif #GetPlayers() >= 1 and (now - lastAutoAt) >= AUTO_INTERVAL_S * 1000 then
            rotIdx = (rotIdx % #rotation) + 1
            startEvent(rotation[rotIdx])
        end
    end
end)

-- Reportes dos clientes
RegisterNetEvent('vimp_fm:score', function(kind, value)
    local src = tonumber(source)
    if not active or active.kind ~= kind then return end
    local v = tonumber(value) or 0
    if v < 0 then return end
    if kind == 'velocidade' or kind == 'direcao' then
        local seen = active.seen and active.seen[src]
        if not seen or v ~= v then return end
        -- O jogo mede mais vezes que o servidor (150 ms contra 250 ms); mais do que isso nao aconteceu.
        local most = kind == 'velocidade' and math.min(seen.top * 1.1 + 15.0, TOP_KMH) or seen.fast * 2 + 4
        v = math.min(v, most)
        if v > (active.scores[src] or 0) then
            active.scores[src] = v
        end
    elseif kind == 'rei' or kind == 'combate' then
        active.lastAt = active.lastAt or {}
        local now = GetGameTimer()
        if now - (active.lastAt[src] or -1000) < 900 or not near(src, active.zone, active.zone.r) then return end
        active.lastAt[src] = now
        active.scores[src] = (active.scores[src] or 0) + 1
    end
end)

RegisterNetEvent('vimp_fm:cpHit', function(cpId)
    local src = tonumber(source)
    if not active or active.kind ~= 'checkpoints' then return end
    local id = math.tointeger(tonumber(cpId))
    for _, cp in ipairs(active.checkpoints or {}) do
        if cp.id == id and not cp.taken then
            if not near(src, cp, 18.0) then return end
            cp.taken = true
            active.scores[src] = (active.scores[src] or 0) + 1
            TriggerEvent('vimp_online:reward', src, 2500, 120, 'freemode', 'Checkpoint do Modo Livre')
            local remaining = 0
            for _, c2 in ipairs(active.checkpoints) do
                if not c2.taken then remaining = remaining + 1 end
            end
            syncEventState()
            if remaining == 0 then endActiveEvent(false) end
            return
        end
    end
end)

RegisterNetEvent('vimp_fm:cargoPickup', function()
    local src = tonumber(source)
    if not active or active.kind ~= 'carga' or active.carrier ~= nil then return end
    if not near(src, active.zone, active.zone.r) then return end
    active.carrier = src
    active.objective = (GetPlayerName(src) or 'Jogador') .. ' esta com a carga!'
    broadcast(('%s pegou a carga! Leve ate o destino.'):format(GetPlayerName(src) or ('#' .. src)))
    syncEventState()
end)

RegisterNetEvent('vimp_fm:cargoDrop', function()
    local src = tonumber(source)
    if not active or active.kind ~= 'carga' or active.carrier ~= src then return end
    active.carrier = nil
    local c = GetEntityCoords(GetPlayerPed(src))
    if c and not (c.x == 0.0 and c.y == 0.0) then active.zone = { x = c.x, y = c.y, z = c.z, r = 18.0 } end
    active.objective = 'A carga caiu! Recupere-a antes dos outros!'
    broadcast('A carga caiu no chao! Qualquer jogador pode pegar.')
    syncEventState()
end)

RegisterNetEvent('vimp_fm:cargoDeliver', function()
    local src = tonumber(source)
    if not active or active.kind ~= 'carga' or active.carrier ~= src then return end
    if not near(src, active.dropoff, active.dropoff.r) then return end
    active.scores[src] = 1
    broadcast(('%s entregou a carga e venceu a Disputa de Carga!'):format(GetPlayerName(src) or ('#' .. src)))
    endActiveEvent(false)
end)

RegisterNetEvent('vimp_fm:targetKilled', function()
    local src = tonumber(source)
    if not active or active.kind ~= 'alvo' or src ~= active.host then return end
    -- (O alvo so existe no jogo do anfitriao. Uma arma de longe alcanca uns 300 m.)
    if GetGameTimer() - active.startedAt < 5000 or not near(src, active.zone, 300.0) then return end
    active.scores[src] = 1
    broadcast(('%s eliminou o alvo prioritario!'):format(GetPlayerName(src) or ('#' .. src)))
    endActiveEvent(false)
end)

RegisterNetEvent('vimp_fm:targetPos', function(x, y, z)
    local src = tonumber(source)
    if not active or active.kind ~= 'alvo' or src ~= active.host then return end
    x, y, z = tonumber(x), tonumber(y), tonumber(z)
    if not (x and y and z) or not (math.abs(x) < 50000 and math.abs(y) < 50000 and math.abs(z) < 5000) then return end
    -- (Um alvo em fuga nao salta pelo mapa.)
    local dx, dy = x - active.zone.x, y - active.zone.y
    if math.sqrt(dx * dx + dy * dy) > 150.0 then return end
    active.zone = { x = x, y = y, z = z, r = 20.0 }
end)

-- Time Trials (Contra o Relogio solo)
RegisterNetEvent('vimp_fm:ttFinish', function(trialId, elapsedMs)
    local src = tonumber(source)
    local tt = activeTT[src]
    if not tt or tt.trial.id ~= trialId then return end
    if tt.cp <= #tt.trial.points then
        activeTT[src] = nil
        return tell(src, 'O servidor nao viu voce passar por todos os pontos: este tempo nao vale.')
    end
    local ms = math.max(1000, GetGameTimer() - tt.startMs)
    activeTT[src] = nil
    local rec = ttRecords[tt.trial.id]
    local isRec = (not rec or ms < rec.ms)
    if isRec then
        ttRecords[tt.trial.id] = { ms = ms, holder = GetPlayerName(src) or ('#' .. src) }
        saveTtRecords()
    end
    if ms <= tt.trial.parMs then
        TriggerEvent('vimp_online:reward', src, 50000, 2500, 'timetrial',
            ('%s (%s <= %s)'):format(tt.trial.name, fmtTime(ms), fmtTime(tt.trial.parMs)))
        broadcast(('%s bateu o tempo-alvo em %s com %s!'):format(
            GetPlayerName(src) or ('#' .. src), tt.trial.name, fmtTime(ms)))
    else
        TriggerEvent('vimp_online:reward', src, 8000, 400, 'timetrial',
            ('%s concluido em %s'):format(tt.trial.name, fmtTime(ms)))
        tell(src, ('Tempo: %s (alvo: %s). Tente de novo com /tt!'):format(fmtTime(ms), fmtTime(tt.trial.parMs)))
    end
end)

-- Comandos
RegisterCommand('eventos', function(src)
    tell(src, '=== Eventos do Modo Livre ===')
    tell(src, '  /evento rei          - Rei do Castelo (area)')
    tell(src, '  /evento carga        - Disputa de Carga (pegar e entregar)')
    tell(src, '  /evento alvo         - Caca ao Alvo (NPC em fuga)')
    tell(src, '  /evento velocidade   - Desafio: Maior Velocidade')
    tell(src, '  /evento direcao      - Desafio: Direcao Perigosa sem bater')
    tell(src, '  /evento combate      - Zona Quente (sobrevivencia/combate)')
    tell(src, '  /evento checkpoints  - Desafio de Checkpoints no mapa')
    tell(src, '  /evento proximo      - inicia o proximo evento da rotacao')
    tell(src, '  /evento parar        - encerra o evento atual')
    tell(src, '  /timetrial [ir|parar]- Contra o Relogio solo (atalho: /tt)')
end, false)

RegisterCommand('evento', function(src, args)
    local sub = tostring(args[1] or ''):lower()
    if sub == '' then return ExecuteCommand('eventos') end
    if sub ~= 'timetrial' and not isAdmin(src, 'evento') then
        -- Um jogador pede um evento quando nao ha outro; parar ou trocar e dos admins.
        if sub == 'parar' then return tell(src, 'Apenas admins podem parar um evento.') end
        if active then return tell(src, 'Ja ha um evento ativo. Aguarde ele terminar.') end
        local left = endedAt and ASKED_INTERVAL_S - (GetGameTimer() - endedAt) // 1000 or 0
        if left > 0 then return tell(src, ('Aguarde %d s para pedir outro evento.'):format(left)) end
    end
    if sub == 'parar' then
        if not active then return tell(src, 'Nenhum evento ativo.') end
        endActiveEvent(true)
        broadcast('Evento do Modo Livre encerrado.')
        return
    end
    if sub == 'proximo' then
        rotIdx = (rotIdx % #rotation) + 1
        startEvent(rotation[rotIdx])
        return
    end
    if sub == 'timetrial' then
        local tt = currentTimeTrial()
        if src == 0 then return tell(0, 'Use /tt no jogo.') end
        activeTT[src] = { trial = tt, startMs = GetGameTimer(), cp = 1 }
        TriggerClientEvent('vimp_fm:ttStart', src, tt, false)
        return
    end
    if not startEvent(sub) then
        tell(src, 'Evento invalido. Use /eventos para ver a lista.')
    end
end, false)

local function cmdTimeTrial(src, args)
    if src == 0 then return tell(0, 'Use no jogo.') end
    local sub = tostring(args[1] or ''):lower()
    if sub == 'parar' then
        activeTT[src] = nil
        TriggerClientEvent('vimp_fm:ttStop', src)
        tell(src, 'Contra o Relogio cancelado.')
        return
    end
    local tt = currentTimeTrial()
    local rec = ttRecords[tt.id]
    activeTT[src] = { trial = tt, startMs = GetGameTimer(), cp = 1 }
    TriggerClientEvent('vimp_fm:ttStart', src, tt, sub == 'ir')
    tell(src, ('%s iniciado! Tempo-alvo: %s%s'):format(
        tt.name, fmtTime(tt.parMs), rec and (' | Recorde: ' .. fmtTime(rec.ms) .. ' (' .. rec.holder .. ')') or ''))
end

RegisterCommand('timetrial', cmdTimeTrial, false)
RegisterCommand('tt', cmdTimeTrial, false)

AddEventHandler('playerDropped', function()
    local src = tonumber(source) or 0
    activeTT[src] = nil
    if active and active.kind == 'carga' and active.carrier == src then
        active.carrier = nil
        active.objective = 'O portador saiu! A carga esta solta!'
        syncEventState()
    end
    if active and active.host == src then
        active.host = pickHost()
    end
end)

loadTtRecords()
print('[vimp-freemode] pronto: 7 eventos do Modo Livre + 3 Contra o Relogio (auto a cada 6 min).')
