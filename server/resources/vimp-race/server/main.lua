-- vimp-race v2.0.0 (server): corridas estilo modo historia com organizadores na rua,
-- grid 2x3 preenchido por NPCs em supercarros, voltas, checkpoints 3D e placar unificado.

local KVP_TRACKS = 'vimp_race_custom_tracks_v1'
local KVP_RECORDS = 'vimp_race_records_v1'
local FINISH_GRACE_MS = 45000
local COUNTDOWN_SECONDS = 3
local DEFAULT_TARGET_GRID = 6
local MAX_NPCS = 5

local builtinTracks = {
    {
        id = 'builtin:vice_city_sprint',
        name = 'Vice City Sprint',
        builtin = true,
        points = {
            { x = -1618.1, y = 398.0, z = 3.4 },   -- Vice Auto Customs
            { x = -1303.6, y = 819.0, z = 6.6 },   -- Salon Belle
            { x = -1371.9, y = 786.6, z = 4.6 },   -- Bump & Grind
            { x = -785.2,  y = 487.6, z = 3.4 },   -- The Vault
            { x = -1220.6, y = -125.6, z = 2.2 },  -- Riverbank Bar
            { x = -1293.1, y = -395.3, z = 3.3 },  -- Liquor Store
        },
    },
    {
        id = 'builtin:praia_de_vice',
        name = 'Praia de Vice',
        builtin = true,
        points = {
            { x = -2283.9, y = -5936.5, z = 2.9 }, -- Vice Beach
            { x = -2245.7, y = -5276.7, z = 3.6 }, -- The Rusty Anchor
            { x = -2283.9, y = -5936.5, z = 2.9 }, -- Volta a Vice Beach
        },
    },
    {
        id = 'builtin:leonida_norte',
        name = 'Leonida Norte',
        builtin = true,
        points = {
            { x = -436.6,  y = 1631.9, z = 4.0 },  -- Bayside
            { x = -372.3,  y = 1557.4, z = 3.0 },  -- Electric Boulevard
            { x = -1390.3, y = 2868.3, z = 11.2 }, -- Peewees Belville
            { x = -1311.5, y = 2890.5, z = 11.5 }, -- Empowered Electronics
        },
    },
}

local npcRoster = {
    { name = 'Mateo',   veh = 'tempesta',  ped = 'cs_alex',   speed = 54.0, plate = 'MATEO'  },
    { name = 'Camila',  veh = 'coquette4', ped = 'cs_alicia', speed = 51.5, plate = 'CAMILA' },
    { name = 'Rico',    veh = 'furia',     ped = 'cs_abel',   speed = 49.5, plate = 'RICO'   },
    { name = 'Valeria', veh = 'thrax',     ped = 'cs_andrea', speed = 47.5, plate = 'VALERI' },
    { name = 'Dante',   veh = 'zorrusso',  ped = 'cs_ali',    speed = 46.0, plate = 'DANTE'  },
}

local customTracks = {}
local records = {}
local builders = {}  -- [src] = { name = ..., points = { {x,y,z}, ... } }
local pendingWp = {} -- [src] = trackName
local activeRace = nil
local raceSeq = 0
local configNpcFill = nil -- nil = auto (completa grid ate 6), ou 0..5
local configLaps = 1

local function tell(src, text)
    if src == 0 then
        print('[corrida] ' .. tostring(text))
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'corrida', tostring(text) } })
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
    print('[corrida] ' .. tostring(text))
    TriggerClientEvent('chat:addMessage', -1, { args = { 'corrida', tostring(text) } })
end

local function fmtTime(ms)
    ms = math.max(0, math.floor(tonumber(ms) or 0))
    local mins = ms // 60000
    local secs = (ms % 60000) // 1000
    local tenths = (ms % 1000) // 100
    return ('%02d:%02d.%d'):format(mins, secs, tenths)
end

local function slugify(name)
    local s = tostring(name or ''):lower():gsub('[^a-z0-9]+', '_'):gsub('^_+', ''):gsub('_+$', '')
    if s == '' then s = 'pista' end
    return s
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

local function loadPersistence()
    if type(GetResourceKvpString) ~= 'function' then return end
    local okT, rawT = pcall(GetResourceKvpString, KVP_TRACKS)
    if okT then
        local decoded = safeJsonDecode(rawT)
        if type(decoded) == 'table' then
            customTracks = {}
            for _, t in ipairs(decoded) do
                if type(t) == 'table' and type(t.name) == 'string' and type(t.points) == 'table' and #t.points >= 2 then
                    customTracks[#customTracks + 1] = {
                        id = tostring(t.id or ('custom:' .. slugify(t.name))),
                        name = t.name,
                        builtin = false,
                        author = t.author,
                        points = t.points,
                    }
                end
            end
        end
    end
    local okR, rawR = pcall(GetResourceKvpString, KVP_RECORDS)
    if okR then
        local decoded = safeJsonDecode(rawR)
        if type(decoded) == 'table' then
            records = decoded
        end
    end
end

local function saveCustomTracks()
    if type(SetResourceKvp) ~= 'function' then return end
    local raw = safeJsonEncode(customTracks)
    if raw then pcall(SetResourceKvp, KVP_TRACKS, raw) end
end

local function saveRecords()
    if type(SetResourceKvp) ~= 'function' then return end
    local raw = safeJsonEncode(records)
    if raw then pcall(SetResourceKvp, KVP_RECORDS, raw) end
end

local function allTracks()
    local list = {}
    for _, t in ipairs(builtinTracks) do list[#list + 1] = t end
    for _, t in ipairs(customTracks) do list[#list + 1] = t end
    return list
end

local function findTrack(query)
    if not query or query == '' then return nil end
    local list = allTracks()
    local num = math.tointeger(tonumber(query))
    if num and num >= 1 and num <= #list then
        return list[num]
    end
    local q = query:lower()
    for _, t in ipairs(list) do
        if t.name:lower() == q then return t end
    end
    for _, t in ipairs(list) do
        if t.name:lower():find(q, 1, true) then return t end
    end
    return nil
end

local function dist2d(a, b)
    local dx = (a.x or 0.0) - (b.x or 0.0)
    local dy = (a.y or 0.0) - (b.y or 0.0)
    return math.sqrt(dx * dx + dy * dy)
end

-- O premio inteiro e de uma pista de 2 km ou mais: uma de 40 m entre dois pontos nao paga como uma corrida.
local function rewardShare(race)
    local length = 0.0
    for i = 2, #race.track.points do length = length + dist2d(race.track.points[i - 1], race.track.points[i]) end
    return math.min(1.0, length * race.laps / 2000.0)
end

local function headingDeg(fromPt, toPt)
    local dx = (toPt.x or 0.0) - (fromPt.x or 0.0)
    local dy = (toPt.y or 0.0) - (fromPt.y or 0.0)
    local deg = math.deg(math.atan(-dx, dy))
    return (deg + 360.0) % 360.0
end

local function gridPosition(track, slot)
    local p1 = track.points[1]
    local p2 = track.points[2] or p1
    local dx = (p2.x or 0.0) - (p1.x or 0.0)
    local dy = (p2.y or 0.0) - (p1.y or 0.0)
    local len = math.sqrt(dx * dx + dy * dy)
    if len < 0.01 then dx, dy, len = 0.0, 1.0, 1.0 end
    local fx, fy = dx / len, dy / len
    local rx, ry = fy, -fx
    local row = (slot - 1) // 2
    local side = ((slot - 1) % 2 == 0) and -1.0 or 1.0
    local lat = side * 2.8
    local back = row * 7.8
    return {
        x = (p1.x or 0.0) + rx * lat - fx * back,
        y = (p1.y or 0.0) + ry * lat - fy * back,
        z = (p1.z or 0.0) + 0.6,
        heading = headingDeg(p1, p2),
    }
end

local function racerCount(race)
    local c = 0
    for _ in pairs(race.racers) do c = c + 1 end
    return c
end

local function humanCount(race)
    local c = 0
    for _, r in pairs(race.racers) do
        if not r.isNpc then c = c + 1 end
    end
    return c
end

local function totalCheckpointsFor(race)
    return #race.track.points
end

local function sortedRacers(race)
    local list = {}
    for _, r in pairs(race.racers) do
        list[#list + 1] = r
    end
    table.sort(list, function(a, b)
        if a.finished ~= b.finished then return a.finished end
        if a.finished and b.finished then
            if a.finishMs ~= b.finishMs then return a.finishMs < b.finishMs end
            return (a.slot or 0) < (b.slot or 0)
        end
        if a.lap ~= b.lap then return a.lap > b.lap end
        if a.cp ~= b.cp then return a.cp > b.cp end
        if a.dist ~= b.dist then return a.dist < b.dist end
        return (a.slot or 0) < (b.slot or 0)
    end)
    return list
end

local function buildRankingPayload(race)
    local ordered = sortedRacers(race)
    local payload = {}
    for pos, r in ipairs(ordered) do
        payload[#payload + 1] = {
            id = r.id,
            name = r.name,
            isNpc = r.isNpc == true,
            pos = pos,
            cp = r.cp,
            lap = r.lap,
            finished = r.finished,
            finishMs = r.finishMs or 0,
        }
    end
    return ordered, payload
end

local function pushRanks(race)
    local ordered, payload = buildRankingPayload(race)
    local total = #ordered
    local nowMs = GetGameTimer()
    for pos, r in ipairs(ordered) do
        if not r.isNpc then
            TriggerClientEvent('vimp_race:ranks', r.id, {
                pos = pos,
                total = total,
                state = race.state,
                startMs = race.startMs,
                nowMs = nowMs,
                top = payload,
            })
        end
    end
end

local function buildTriggerList()
    local list = {}
    for i, t in ipairs(builtinTracks) do
        local p1 = t.points[1]
        local p2 = t.points[2] or p1
        local rec = records[t.id]
        list[#list + 1] = {
            index = i,
            id = t.id,
            name = t.name,
            x = p1.x,
            y = p1.y,
            z = p1.z,
            heading = headingDeg(p1, p2),
            checkpoints = #t.points,
            laps = configLaps,
            recordText = rec and (fmtTime(rec.ms) .. ' (' .. rec.holder .. ')') or nil,
        }
    end
    return list
end

local function broadcastTriggers()
    TriggerClientEvent('vimp_race:triggers', -1, buildTriggerList())
end

local function desiredNpcCount(humans)
    if configNpcFill ~= nil then
        return math.max(0, math.min(MAX_NPCS, configNpcFill))
    end
    return math.max(0, math.min(MAX_NPCS, DEFAULT_TARGET_GRID - humans))
end

local function sendLobbyState(src, race)
    local r = race.racers[src]
    if not r then return end
    TriggerClientEvent('vimp_race:joined', src, {
        raceId = race.id,
        name = race.track.name,
        points = race.track.points,
        totalCp = #race.track.points,
        laps = race.laps,
        state = race.state,
        slot = r.slot,
        host = race.host,
        isHost = (src == race.host),
        racers = humanCount(race),
        plannedNpcs = desiredNpcCount(humanCount(race)),
        grid = gridPosition(race.track, r.slot),
    })
end

local function stopRace(reason)
    if not activeRace then return end
    local race = activeRace
    activeRace = nil
    for _, r in pairs(race.racers) do
        if not r.isNpc then
            TriggerClientEvent('vimp_race:stop', r.id, reason or 'Corrida encerrada.')
        end
    end
    if reason and reason ~= '' then
        broadcast(reason)
    end
end

local function buildSummary(race)
    local ordered = sortedRacers(race)
    local summary = {}
    for i = 1, math.min(6, #ordered) do
        local r = ordered[i]
        summary[#summary + 1] = {
            pos = i,
            name = r.name,
            isNpc = r.isNpc == true,
            finished = r.finished == true,
            finishMs = r.finishMs or 0,
            timeText = r.finished and fmtTime(r.finishMs) or 'DNF',
        }
    end
    return ordered, summary
end

local function finishRaceIfReady(race)
    if not activeRace or activeRace.id ~= race.id then return end
    local allHumansDone = true
    local anyHumanDone = false
    for _, r in pairs(race.racers) do
        if not r.isNpc then
            if r.finished then anyHumanDone = true else allHumansDone = false end
        end
    end
    if allHumansDone then
        local _, summary = buildSummary(race)
        local topText = {}
        for i = 1, math.min(3, #summary) do
            local s = summary[i]
            topText[#topText + 1] = ('%do %s%s (%s)'):format(s.pos, s.name, s.isNpc and ' [NPC]' or '', s.timeText)
        end
        activeRace = nil
        for _, r in pairs(race.racers) do
            if not r.isNpc then
                TriggerClientEvent('vimp_race:done', r.id, {
                    name = race.track.name,
                    summary = summary,
                })
            end
        end
        broadcast(('Corrida "%s" finalizada! %s'):format(race.track.name, table.concat(topText, ' | ')))
    elseif anyHumanDone and not race.finishDeadline then
        race.finishDeadline = GetGameTimer() + FINISH_GRACE_MS
        broadcast(('Um jogador cruzou a linha! %d segundos para os demais terminarem.'):format(FINISH_GRACE_MS // 1000))
    end
end

local function addHumanRacer(src, race)
    if race.racers[src] then
        tell(src, 'Voce ja esta nesta corrida.')
        return false
    end
    race.nextSlot = race.nextSlot + 1
    race.racers[src] = {
        id = src,
        name = GetPlayerName(src) or ('Jogador ' .. src),
        isNpc = false,
        slot = race.nextSlot,
        lap = 1,
        cp = (#race.track.points >= 2) and 2 or 1,
        dist = 999999.0,
        finished = false,
        finishMs = 0,
    }
    sendLobbyState(src, race)
    pushRanks(race)
    return true
end

local function openLobby(hostSrc, track)
    if activeRace then
        tell(hostSrc, ('Ja existe uma corrida ativa: "%s". Use /entrar ou aguarde terminar (/parar para cancelar).'):format(activeRace.track.name))
        return
    end
    raceSeq = raceSeq + 1
    local laps = (track.ephemeral and 1) or configLaps
    activeRace = {
        id = raceSeq,
        host = hostSrc,
        track = track,
        laps = laps,
        state = 'lobby',
        racers = {},
        npcs = {},
        nextSlot = 0,
        startMs = 0,
        finishDeadline = nil,
    }
    addHumanRacer(hostSrc, activeRace)
    local rec = records[track.id]
    local recText = rec and (' Recorde: %s (%s).'):format(fmtTime(rec.ms), rec.holder) or ''
    local npcEst = desiredNpcCount(1)
    broadcast(('Lobby aberto: "%s" (%d checkpoints, %d volta(s), +%d NPC(s)) por %s.%s Digite /entrar ou aperte E / /iniciar para largar!'):format(
        track.name, #track.points, laps, npcEst, GetPlayerName(hostSrc) or ('#' .. hostSrc), recText))
end

local function startRaceCountdown(race)
    if not activeRace or activeRace.id ~= race.id then return end
    if race.state ~= 'lobby' then return end
    race.state = 'countdown'
    local raceId = race.id

    -- Ordena humanos primeiro
    local humans = {}
    for _, r in pairs(race.racers) do
        if not r.isNpc then humans[#humans + 1] = r end
    end
    table.sort(humans, function(a, b) return (a.slot or 0) < (b.slot or 0) end)

    local slotIdx = 0
    for _, r in ipairs(humans) do
        slotIdx = slotIdx + 1
        r.slot = slotIdx
        r.lap = 1
        r.cp = (#race.track.points >= 2) and 2 or 1
        r.finished = false
        r.finishMs = 0
    end

    -- Adiciona NPCs para completar o grid (ate 6 ou o valor de /corrida npcs)
    local nCount = desiredNpcCount(#humans)
    local npcPayload = {}
    race.npcs = {}
    for i = 1, nCount do
        local def = npcRoster[i]
        slotIdx = slotIdx + 1
        local npcId = 'npc:' .. tostring(i)
        local grid = gridPosition(race.track, slotIdx)
        race.racers[npcId] = {
            id = npcId,
            name = def.name,
            isNpc = true,
            slot = slotIdx,
            lap = 1,
            cp = (#race.track.points >= 2) and 2 or 1,
            dist = 999999.0,
            finished = false,
            finishMs = 0,
        }
        local entry = {
            id = npcId,
            name = def.name,
            veh = def.veh,
            ped = def.ped,
            speed = def.speed,
            plate = def.plate,
            slot = slotIdx,
            grid = grid,
        }
        race.npcs[#race.npcs + 1] = entry
        npcPayload[#npcPayload + 1] = entry
    end

    local totalRacers = slotIdx
    for _, r in ipairs(humans) do
        TriggerClientEvent('vimp_race:prepare', r.id, {
            raceId = race.id,
            grid = gridPosition(race.track, r.slot),
            total = totalRacers,
            pos = r.slot,
            laps = race.laps,
            isHost = (r.id == race.host),
            npcs = (r.id == race.host) and npcPayload or {},
        })
    end
    broadcast(('Corrida "%s" alinhada no grid: %d jogador(es) + %d NPC(s) (%d volta(s))!'):format(
        race.track.name, #humans, nCount, race.laps))

    CreateThread(function()
        Wait(3000) -- tempo para spawnar carro do jogador, NPCs e carregar colisao
        for n = COUNTDOWN_SECONDS, 1, -1 do
            if not activeRace or activeRace.id ~= raceId or activeRace.state ~= 'countdown' then return end
            for _, r in pairs(activeRace.racers) do
                if not r.isNpc then
                    TriggerClientEvent('vimp_race:countdown', r.id, n)
                end
            end
            Wait(1000)
        end
        if not activeRace or activeRace.id ~= raceId then return end
        activeRace.state = 'racing'
        activeRace.startMs = GetGameTimer()
        for _, r in pairs(activeRace.racers) do
            if not r.isNpc then
                TriggerClientEvent('vimp_race:go', r.id, activeRace.startMs)
            end
        end
        pushRanks(activeRace)
        broadcast(('VAI! Corrida "%s" iniciada!'):format(activeRace.track.name))
    end)
end

-- Loop de placar unificado (players + NPCs) e tempo limite
CreateThread(function()
    while true do
        Wait(400)
        if activeRace and activeRace.state == 'racing' then
            pushRanks(activeRace)
            if activeRace.finishDeadline and GetGameTimer() >= activeRace.finishDeadline then
                local race = activeRace
                local _, summary = buildSummary(race)
                local topText = {}
                for i = 1, math.min(3, #summary) do
                    local s = summary[i]
                    topText[#topText + 1] = ('%do %s%s (%s)'):format(s.pos, s.name, s.isNpc and ' [NPC]' or '', s.timeText)
                end
                activeRace = nil
                for _, r in pairs(race.racers) do
                    if not r.isNpc then
                        TriggerClientEvent('vimp_race:done', r.id, {
                            name = race.track.name,
                            summary = summary,
                        })
                    end
                end
                broadcast(('Tempo esgotado em "%s"! %s'):format(race.track.name, table.concat(topText, ' | ')))
            end
        end
    end
end)

local function handleCheckpointHit(race, r, isHuman, src)
    local totalCp = totalCheckpointsFor(race)
    if r.cp >= totalCp then
        if r.lap < race.laps then
            r.lap = r.lap + 1
            r.cp = (totalCp >= 2) and 2 or 1
            if isHuman then
                TriggerClientEvent('vimp_race:nextCp', src, r.cp, r.lap)
                tell(src, ('Volta %d / %d!'):format(r.lap, race.laps))
            end
            pushRanks(race)
            return true, r.cp, r.lap
        end
        r.finished = true
        r.finishMs = GetGameTimer() - race.startMs
        local ordered = sortedRacers(race)
        local pos = 1
        for i, item in ipairs(ordered) do
            if item.id == r.id then pos = i break end
        end
        local recTag = ''
        if isHuman and not race.track.ephemeral then
            local prev = records[race.track.id]
            if not prev or r.finishMs < prev.ms then
                records[race.track.id] = { ms = r.finishMs, holder = r.name }
                saveRecords()
                recTag = ' [NOVO RECORDE!]'
                broadcastTriggers()
            end
        end
        broadcast(('%s%s terminou em %do lugar em %s!%s'):format(
            r.name, r.isNpc and ' [NPC]' or '', pos, fmtTime(r.finishMs), recTag))
        if isHuman then
            TriggerClientEvent('vimp_race:finished', src, pos, #ordered, r.finishMs, recTag ~= '')
            local rewardCash = (pos == 1 and 25000) or (pos == 2 and 15000) or (pos == 3 and 10000) or 6000
            local share = race.track.builtin and 1.0 or rewardShare(race)
            local rewardRp = (pos == 1 and 1200) or (pos == 2 and 800) or (pos == 3 and 500) or 300
            TriggerEvent('vimp_online:reward', src, math.floor(rewardCash * share), math.floor(rewardRp * share), 'race',
                ('Corrida %s (%do lugar)'):format(race.track.name, pos))
        end
        pushRanks(race)
        finishRaceIfReady(race)
        return false, totalCp, r.lap
    else
        r.cp = r.cp + 1
        local prevPt = race.track.points[r.cp - 1]
        local nextPt = race.track.points[r.cp]
        r.dist = (prevPt and nextPt) and dist2d(prevPt, nextPt) or 0.0
        if isHuman then
            TriggerClientEvent('vimp_race:nextCp', src, r.cp, r.lap)
        end
        pushRanks(race)
        return true, r.cp, r.lap
    end
end

-- Eventos do cliente
RegisterNetEvent('vimp_race:reqTriggers', function()
    local src = tonumber(source)
    if src and src > 0 then
        TriggerClientEvent('vimp_race:triggers', src, buildTriggerList())
    end
end)

RegisterNetEvent('vimp_race:startAtTrigger', function(trackIdx)
    local src = tonumber(source)
    if not src or src <= 0 then return end
    local idx = math.tointeger(tonumber(trackIdx))
    local track = idx and builtinTracks[idx]
    if not track then return end
    if not activeRace then
        openLobby(src, track)
        return
    end
    if activeRace.state == 'lobby' and activeRace.track.id == track.id then
        if activeRace.host == src then
            startRaceCountdown(activeRace)
        elseif not activeRace.racers[src] then
            if addHumanRacer(src, activeRace) then
                broadcast(('%s entrou na corrida "%s"!'):format(GetPlayerName(src) or ('#' .. src), activeRace.track.name))
            end
        else
            tell(src, 'Aguardando o host apertar E ou usar /iniciar.')
        end
        return
    end
    tell(src, ('Ja existe uma corrida ativa: "%s".'):format(activeRace.track.name))
end)

-- So a distancia: em que ponto e volta esta, o servidor conta pelos pontos por onde o viu passar.
RegisterNetEvent('vimp_race:progress', function(raceId, _, _, dist)
    local src = tonumber(source)
    if not activeRace or activeRace.id ~= raceId or activeRace.state ~= 'racing' then return end
    local r = activeRace.racers[src]
    if not r or r.finished then return end
    local d = tonumber(dist)
    if d and d >= 0.0 then r.dist = d end
end)

RegisterNetEvent('vimp_race:hitCp', function(raceId, cp, lap)
    local src = tonumber(source)
    if not activeRace or activeRace.id ~= raceId or activeRace.state ~= 'racing' then return end
    local r = activeRace.racers[src]
    if not r or r.finished then return end
    if math.tointeger(tonumber(cp)) ~= r.cp then return end
    if lap and math.tointeger(tonumber(lap)) ~= r.lap then return end
    if not near(src, activeRace.track.points[r.cp], 30.0) then return end
    handleCheckpointHit(activeRace, r, true, src)
end)

RegisterNetEvent('vimp_race:npcProgress', function(raceId, npcId, cp, lap, dist)
    local src = tonumber(source)
    if not activeRace or activeRace.id ~= raceId or activeRace.state ~= 'racing' then return end
    if src ~= activeRace.host then return end
    local r = activeRace.racers[tostring(npcId)]
    if not r or not r.isNpc or r.finished then return end
    local nCp = math.tointeger(tonumber(cp))
    local nLap = math.tointeger(tonumber(lap))
    if nCp and nCp >= 1 and nCp <= #activeRace.track.points then r.cp = nCp end
    if nLap and nLap >= 1 and nLap <= activeRace.laps then r.lap = nLap end
    local d = tonumber(dist)
    if d and d >= 0.0 then r.dist = d end
end)

RegisterNetEvent('vimp_race:npcHitCp', function(raceId, npcId, cp, lap)
    local src = tonumber(source)
    if not activeRace or activeRace.id ~= raceId or activeRace.state ~= 'racing' then return end
    if src ~= activeRace.host then return end
    local r = activeRace.racers[tostring(npcId)]
    if not r or not r.isNpc or r.finished then return end
    if math.tointeger(tonumber(cp)) ~= r.cp then return end
    if lap and math.tointeger(tonumber(lap)) ~= r.lap then return end
    local cont, nextCp, nextLap = handleCheckpointHit(activeRace, r, false, src)
    if activeRace and activeRace.id == raceId then
        TriggerClientEvent('vimp_race:npcNextCp', src, npcId, cont, nextCp, nextLap)
    end
end)

RegisterNetEvent('vimp_race:wpResult', function(ok, sx, sy, sz, ex, ey, ez, errMsg)
    local src = tonumber(source)
    local name = pendingWp[src]
    pendingWp[src] = nil
    if not name then return end
    if not ok then
        tell(src, errMsg or 'Marque um ponto no mapa (waypoint) antes de usar /corrida wp.')
        return
    end
    local p1 = { x = tonumber(sx) or 0.0, y = tonumber(sy) or 0.0, z = tonumber(sz) or 0.0 }
    local p2 = { x = tonumber(ex) or 0.0, y = tonumber(ey) or 0.0, z = tonumber(ez) or 0.0 }
    if not near(src, p1, 30.0) then return end
    if dist2d(p1, p2) < 40.0 then
        tell(src, 'O ponto marcado no mapa precisa estar a pelo menos 40 m de voce.')
        return
    end
    openLobby(src, {
        id = 'wp:' .. tostring(raceSeq + 1),
        name = name,
        builtin = false,
        ephemeral = true,
        points = { p1, p2 },
    })
end)

RegisterNetEvent('vimp_race:pointResult', function(x, y, z)
    local src = tonumber(source)
    local b = builders[src]
    if not b then return end
    if #b.points >= 60 then return tell(src, 'Uma pista tem no maximo 60 pontos.') end
    if not near(src, { x = tonumber(x) or 0.0, y = tonumber(y) or 0.0 }, 30.0) then return end
    local pt = {
        x = math.floor((tonumber(x) or 0.0) * 10 + 0.5) / 10,
        y = math.floor((tonumber(y) or 0.0) * 10 + 0.5) / 10,
        z = math.floor((tonumber(z) or 0.0) * 10 + 0.5) / 10,
    }
    b.points[#b.points + 1] = pt
    TriggerClientEvent('vimp_race:builderSync', src, b.name, b.points)
    tell(src, ('Checkpoint #%d adicionado em (%.1f, %.1f, %.1f). Use /corrida ponto ou /corrida salvar.'):format(#b.points, pt.x, pt.y, pt.z))
end)

-- Comandos
RegisterCommand('corrida', function(src, args)
    local sub = tostring(args[1] or ''):lower()
    if sub == '' or sub == 'ajuda' or sub == 'help' then
        tell(src, 'Comandos de corrida (modo historia):')
        tell(src, '  Na rua: chegue no marcador rosa e aperte [E] para abrir/iniciar')
        tell(src, '  /corrida pistas          - lista pistas e recordes')
        tell(src, '  /corrida pista <n|nome>  - abre lobby numa pista (ex: /corrida pista 1)')
        tell(src, '  /corrida wp [nome]       - sprint ate o waypoint do mapa')
        tell(src, '  /corrida npcs <0-5|auto> - NPCs no grid (atual: ' .. (configNpcFill == nil and 'auto -> 6 carros' or tostring(configNpcFill)) .. ')')
        tell(src, '  /corrida voltas <1-5>    - numero de voltas (atual: ' .. tostring(configLaps) .. ')')
        tell(src, '  /corrida criar <nome>    - criador (/corrida ponto, /corrida salvar)')
        tell(src, '  /entrar | /iniciar | /sair | /parar')
        return
    end

    if sub == 'pistas' then
        local list = allTracks()
        tell(src, ('Pistas disponiveis (%d):'):format(#list))
        for i, t in ipairs(list) do
            local rec = records[t.id]
            local extra = rec and (' | recorde: ' .. fmtTime(rec.ms) .. ' (' .. rec.holder .. ')') or ''
            local kind = t.builtin and '' or ' [custom]'
            tell(src, ('  %d) %s (%d pts)%s%s'):format(i, t.name, #t.points, kind, extra))
        end
        return
    end

    if sub == 'pista' then
        if src == 0 then return tell(src, 'So um jogador pode abrir corrida no jogo.') end
        local query = table.concat(args, ' ', 2)
        if query == '' then return tell(src, 'Uso: /corrida pista <numero|nome>  (veja /corrida pistas)') end
        local track = findTrack(query)
        if not track then return tell(src, 'Pista nao encontrada. Veja /corrida pistas.') end
        openLobby(src, track)
        return
    end

    if sub == 'npcs' then
        local val = tostring(args[2] or ''):lower()
        if val == 'auto' then
            configNpcFill = nil
            broadcast('NPCs nas corridas: automatico (completa o grid ate 6 carros).')
            return
        end
        local n = math.tointeger(tonumber(val))
        if not n or n < 0 or n > MAX_NPCS then
            return tell(src, 'Uso: /corrida npcs <0-5|auto>')
        end
        configNpcFill = n
        broadcast(('NPCs nas corridas definidos para: %d.'):format(n))
        return
    end

    if sub == 'voltas' then
        local n = math.tointeger(tonumber(args[2]))
        if not n or n < 1 or n > 5 then
            return tell(src, 'Uso: /corrida voltas <1-5>')
        end
        configLaps = n
        broadcast(('Voltas das proximas corridas: %d.'):format(n))
        broadcastTriggers()
        return
    end

    if sub == 'wp' then
        if src == 0 then return tell(src, 'So um jogador pode criar corrida pelo mapa.') end
        if activeRace then
            return tell(src, ('Ja existe uma corrida ativa: "%s".'):format(activeRace.track.name))
        end
        local name = table.concat(args, ' ', 2)
        if name == '' then name = 'Sprint Waypoint' end
        pendingWp[src] = name
        TriggerClientEvent('vimp_race:askWp', src)
        return
    end

    if sub == 'criar' then
        if src == 0 then return tell(src, 'So um jogador pode criar pista.') end
        local name = table.concat(args, ' ', 2)
        if name == '' then return tell(src, 'Uso: /corrida criar <nome>') end
        builders[src] = { name = name, points = {} }
        TriggerClientEvent('vimp_race:builderSync', src, name, {})
        tell(src, ('Criando pista "%s". Va ate a largada e use /corrida ponto.'):format(name))
        return
    end

    if sub == 'ponto' then
        if src == 0 then return end
        if not builders[src] then return tell(src, 'Comece primeiro com /corrida criar <nome>.') end
        TriggerClientEvent('vimp_race:askPoint', src)
        return
    end

    if sub == 'salvar' then
        if src == 0 then return end
        local b = builders[src]
        if not b then return tell(src, 'Voce nao esta criando nenhuma pista.') end
        if #b.points < 2 then return tell(src, 'Marque pelo menos 2 checkpoints com /corrida ponto antes de salvar.') end
        local id = 'custom:' .. slugify(b.name)
        local track = {
            id = id,
            name = b.name,
            builtin = false,
            author = GetPlayerName(src) or ('#' .. src),
            points = b.points,
        }
        local replaced = false
        for i, old in ipairs(customTracks) do
            if old.id == id then
                if old.author ~= track.author and not isAdmin(src, 'corrida') then
                    return tell(src, 'Ja existe uma pista com este nome, de outro jogador. Escolha outro com /corrida criar.')
                end
                customTracks[i] = track
                replaced = true
                break
            end
        end
        if not replaced then customTracks[#customTracks + 1] = track end
        saveCustomTracks()
        builders[src] = nil
        TriggerClientEvent('vimp_race:builderClear', src)
        broadcast(('Nova pista salva: "%s" (%d checkpoints) por %s! Use /corrida pista %s'):format(
            track.name, #track.points, track.author, track.name))
        return
    end

    if sub == 'cancelar' then
        if src == 0 then return end
        if builders[src] then
            builders[src] = nil
            TriggerClientEvent('vimp_race:builderClear', src)
            tell(src, 'Criacao de pista cancelada.')
        else
            tell(src, 'Voce nao esta criando nenhuma pista.')
        end
        return
    end

    tell(src, 'Subcomando desconhecido. Use /corrida para ver os comandos.')
end, false)

RegisterCommand('entrar', function(src)
    if src == 0 then return end
    if not activeRace then return tell(src, 'Nenhuma corrida aberta. Use /corrida pista 1 ou aperte E num marcador na rua.') end
    if activeRace.state ~= 'lobby' then return tell(src, 'A corrida ja comecou! Aguarde a proxima.') end
    if addHumanRacer(src, activeRace) then
        broadcast(('%s entrou na corrida "%s" (%d jogador(es)).'):format(
            GetPlayerName(src) or ('#' .. src), activeRace.track.name, humanCount(activeRace)))
    end
end, false)

RegisterCommand('sair', function(src)
    if src == 0 then return end
    if not activeRace or not activeRace.racers[src] then return tell(src, 'Voce nao esta em nenhuma corrida.') end
    local name = GetPlayerName(src) or ('#' .. src)
    activeRace.racers[src] = nil
    TriggerClientEvent('vimp_race:stop', src, 'Voce saiu da corrida.')
    if humanCount(activeRace) == 0 then
        activeRace = nil
        broadcast('Corrida cancelada: todos os jogadores sairam.')
        return
    end
    if activeRace.host == src then
        for _, r in pairs(activeRace.racers) do
            if not r.isNpc then
                activeRace.host = r.id
                tell(r.id, 'Voce agora e o host da corrida. Use /iniciar quando quiser.')
                break
            end
        end
    end
    broadcast(('%s saiu da corrida.'):format(name))
    pushRanks(activeRace)
    if activeRace.state == 'racing' then finishRaceIfReady(activeRace) end
end, false)

RegisterCommand('iniciar', function(src)
    if not activeRace then return tell(src, 'Nenhuma corrida aberta. Use /corrida pista 1 ou /corrida wp.') end
    if activeRace.state ~= 'lobby' then return tell(src, 'A corrida ja foi iniciada.') end
    if src ~= 0 and activeRace.host ~= src then
        return tell(src, 'Apenas quem abriu a corrida (host) pode usar /iniciar.')
    end
    startRaceCountdown(activeRace)
end, false)

RegisterCommand('parar', function(src)
    if not activeRace then return tell(src, 'Nenhuma corrida ativa.') end
    local allowed = (src == 0) or (activeRace.host == src)
    if not allowed and type(IsPlayerAceAllowed) == 'function' then
        local ok, isAdmin = pcall(IsPlayerAceAllowed, src, 'command.parar')
        if ok and isAdmin then allowed = true end
    end
    if not allowed then return tell(src, 'Apenas o host ou um admin pode cancelar a corrida.') end
    stopRace(('Corrida "%s" cancelada.'):format(activeRace.track.name))
end, false)

AddEventHandler('playerDropped', function()
    local src = tonumber(source) or 0
    builders[src] = nil
    pendingWp[src] = nil
    if activeRace and activeRace.racers[src] then
        activeRace.racers[src] = nil
        if humanCount(activeRace) == 0 then
            activeRace = nil
            return
        end
        if activeRace.host == src then
            for _, r in pairs(activeRace.racers) do
                if not r.isNpc then
                    activeRace.host = r.id
                    tell(r.id, 'O host saiu. Voce agora e o host (/iniciar ou /parar).')
                    break
                end
            end
        end
        if activeRace.state == 'racing' then finishRaceIfReady(activeRace) end
    end
end)

loadPersistence()
print(('[vimp-race] pronto: %d pista(s) padrao, %d customizada(s).'):format(#builtinTracks, #customTracks))
