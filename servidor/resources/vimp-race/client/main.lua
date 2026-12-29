-- vimp-race v2.0.0 (client): corridas estilo modo historia
-- Organizadores e marcadores de largada na rua, grid 2x3 com NPCs em supercarros,
-- semaforo 3-2-1-VAI com som, checkpoints 3D direcionais, portal de chegada e HUD NUI.

local MARKER_CHEVRON = 0x0C5B4035
local FALLBACK_CAR_KEY = 0xC5DFEB180225A12A -- Tempesta (GTA VI 1.0.2.1)
local CP_RADIUS = 20.0
local CP_Z_TOL = 28.0
local TRIGGER_DRAW_DIST = 240.0
local TRIGGER_NPC_DIST = 85.0
local TRIGGER_USE_DIST = 18.0
local VK_E = 0x45
local DRIVE_STYLE_RACING = 786603

local triggers = {}          -- lista de pistas com ponto de largada na rua
local triggerMarkers = {}    -- [index] = handle
local triggerBlips = {}      -- [index] = handle
local triggerPeds = {}       -- [index] = handle (cs_amb_race_organizer)
local promptActiveIdx = nil

local race = nil             -- estado local da corrida
local markers = {}           -- checkpoints 3D da corrida atual
local builderMarkers = {}
local currentBlip = nil
local frozenEntity = 0
local playerSpawnedVeh = 0   -- carro criado automaticamente se o player estava a pe
local npcEntities = {}       -- [npcId] = { ped, veh, modelHash, speed, cp, lap, finished, lastPos, stuckTicks, name }
local topRank = {}
local nuiWasShown = false

local function nui(msg)
    if type(SendNUIMessage) == 'function' then
        pcall(SendNUIMessage, msg)
    end
end

local function clearMarkers(list)
    if type(DeleteWorldMarker) ~= 'function' then
        for i = #list, 1, -1 do list[i] = nil end
        return
    end
    for i = #list, 1, -1 do
        local h = list[i]
        if h then pcall(DeleteWorldMarker, h) end
        list[i] = nil
    end
end

local function deleteEntitySafe(ent)
    if not ent or ent == 0 then return end
    if type(DeletePed) == 'function' then pcall(DeletePed, ent) end
    if type(DeleteVehicle) == 'function' then pcall(DeleteVehicle, ent) end
    if type(DeleteEntity) == 'function' then pcall(DeleteEntity, ent) end
end

local function clearBlip(h)
    if not h or h == 0 or type(RemoveBlip) ~= 'function' then return end
    if type(Citizen) == 'table' and type(Citizen.PointerValueIntInitialized) == 'function' then
        pcall(RemoveBlip, Citizen.PointerValueIntInitialized(h))
    else
        pcall(RemoveBlip, h)
    end
end

local function addBlipSafe(x, y, z, scale, name)
    if type(BlipAddForCoords) ~= 'function' then return nil end
    local styles = { 0x733B2524, 0x63351D54 }
    for _, style in ipairs(styles) do
        local ok, h = pcall(BlipAddForCoords, style, x + 0.0, y + 0.0, z + 0.0)
        if ok and h and h ~= 0 then
            if type(SetBlipScale) == 'function' then pcall(SetBlipScale, h, (scale or 1.2) + 0.0) end
            if name and type(SetBlipCustomName) == 'function' then pcall(SetBlipCustomName, h, tostring(name)) end
            return h
        end
    end
    return nil
end

local function headingDegOf(ent)
    local h = GetEntityHeading(ent) or 0.0
    if math.abs(h) <= 6.2832 + 0.01 then h = math.deg(h) end
    return (h + 360.0) % 360.0
end

local function dirHeading(fromPt, toPt)
    local dx = (toPt.x or 0.0) - (fromPt.x or 0.0)
    local dy = (toPt.y or 0.0) - (fromPt.y or 0.0)
    return (math.deg(math.atan(-dx, dy)) + 360.0) % 360.0
end

local function dist2d(a, b)
    local dx = (a.x or 0.0) - (b.x or 0.0)
    local dy = (a.y or 0.0) - (b.y or 0.0)
    return math.sqrt(dx * dx + dy * dy)
end

local function spawnMarker(pt, zOff, heading, scale, colour, alpha)
    if type(CreateWorldMarker) ~= 'function' then return nil end
    local ok, handle = pcall(
        CreateWorldMarker,
        MARKER_CHEVRON,
        pt.x + 0.0, pt.y + 0.0, (pt.z or 0.0) + (zOff or 1.4),
        0.0, 0.0, (heading or 0.0) + 0.0,
        scale + 0.0, scale + 0.0, scale + 0.0,
        colour, alpha or 235
    )
    if ok and handle and handle ~= false then
        return handle
    end
    return nil
end

local function resolveCarKey(name)
    if type(GetModelKey) == 'function' and name and name ~= '' then
        local ok, k = pcall(GetModelKey, name)
        if ok and k and k ~= 0 then return k end
    end
    return FALLBACK_CAR_KEY
end

local function spawnRaceCar(modelName, x, y, z, headingDeg, plate)
    if type(CreateVehicle) ~= 'function' then return 0, FALLBACK_CAR_KEY end
    local key = resolveCarKey(modelName)
    local ok, veh = pcall(CreateVehicle, key, x + 0.0, y + 0.0, z + 0.0, (headingDeg or 0.0) + 0.0, plate)
    if (not ok or not veh or veh == 0) and key ~= FALLBACK_CAR_KEY then
        key = FALLBACK_CAR_KEY
        ok, veh = pcall(CreateVehicle, key, x + 0.0, y + 0.0, z + 0.0, (headingDeg or 0.0) + 0.0, plate)
    end
    if ok and veh and veh ~= 0 then
        if type(SetVehicleOnGroundProperly) == 'function' then pcall(SetVehicleOnGroundProperly, veh) end
        if type(SetVehicleEngineOn) == 'function' then pcall(SetVehicleEngineOn, veh, true, true, false) end
        if type(SetVehicleFixed) == 'function' then pcall(SetVehicleFixed, veh) end
        return veh, key
    end
    return 0, key
end

local function spawnPedSafe(modelName, x, y, z, headingDeg)
    if type(CreatePed) ~= 'function' then return 0 end
    local hRad = math.rad(headingDeg or 0.0)
    local ok, ped = pcall(CreatePed, 0, modelName, x + 0.0, y + 0.0, z + 0.0, hRad, false, false)
    if ok and ped and ped ~= 0 then
        return ped
    end
    return 0
end

local function clearTriggerVisuals()
    for idx, h in pairs(triggerMarkers) do
        if h and type(DeleteWorldMarker) == 'function' then pcall(DeleteWorldMarker, h) end
        triggerMarkers[idx] = nil
    end
    for idx, ped in pairs(triggerPeds) do
        deleteEntitySafe(ped)
        triggerPeds[idx] = nil
    end
end

local function clearTriggerBlips()
    for idx, b in pairs(triggerBlips) do
        clearBlip(b)
        triggerBlips[idx] = nil
    end
end

local function cleanupNpcs()
    for id, npc in pairs(npcEntities) do
        if npc.ped and npc.ped ~= 0 then deleteEntitySafe(npc.ped) end
        if npc.veh and npc.veh ~= 0 then deleteEntitySafe(npc.veh) end
        npcEntities[id] = nil
    end
end

local function refreshRaceMarkers()
    clearMarkers(markers)
    clearBlip(currentBlip)
    currentBlip = nil
    if not race or not race.points then return end
    local idx = race.cp or 1
    local pt = race.points[idx]
    if not pt then return end
    local isFinalLap = (race.lap or 1) >= (race.laps or 1)
    local isFinish = (idx == #race.points) and isFinalLap
    local nextPt = race.points[idx + 1] or (((race.lap or 1) < (race.laps or 1)) and race.points[2] or nil)
    local h = nextPt and dirHeading(pt, nextPt) or 0.0

    -- Checkpoint principal: chevron grande direcional + anel/base
    local mainColor = isFinish and 'COLOR_GREEN' or 'COLOR_YELLOW'
    local mMain = spawnMarker(pt, 2.2, h, isFinish and 6.8 or 6.0, mainColor, 245)
    if mMain then markers[#markers + 1] = mMain end
    local mBase = spawnMarker(pt, 0.4, h, 3.6, isFinish and 'COLOR_PINK' or 'COLOR_YELLOW', 175)
    if mBase then markers[#markers + 1] = mBase end

    -- Portal duplo na linha de chegada
    if isFinish then
        local rad = math.rad(h)
        local rx, ry = math.cos(rad), math.sin(rad)
        local leftPt = { x = pt.x - rx * 7.5, y = pt.y - ry * 7.5, z = pt.z }
        local rightPt = { x = pt.x + rx * 7.5, y = pt.y + ry * 7.5, z = pt.z }
        local ml = spawnMarker(leftPt, 1.5, h, 4.0, 'COLOR_PINK', 230)
        local mr = spawnMarker(rightPt, 1.5, h, 4.0, 'COLOR_PINK', 230)
        if ml then markers[#markers + 1] = ml end
        if mr then markers[#markers + 1] = mr end
    end

    -- Previa translucida do proximo checkpoint para ler a curva antes
    if nextPt then
        local n2 = race.points[idx + 2]
        local nh = n2 and dirHeading(nextPt, n2) or h
        local isNextFinish = ((idx + 1) == #race.points) and isFinalLap
        local mPrev = spawnMarker(nextPt, 1.8, nh, 3.8, isNextFinish and 'COLOR_GREEN' or 'COLOR_YELLOW', 105)
        if mPrev then markers[#markers + 1] = mPrev end
    end

    currentBlip = addBlipSafe(pt.x, pt.y, pt.z, isFinish and 1.5 or 1.2, isFinish and 'Chegada' or 'Checkpoint')
end

local function activeEntity()
    local ped = PlayerPedId()
    if ped == 0 then return 0 end
    if IsPedInAnyVehicle(ped, false, false, false) then
        local veh = GetVehiclePedIsIn(ped, false)
        if veh and veh ~= 0 then return veh end
    end
    return ped
end

local function unfreezeAll()
    if frozenEntity ~= 0 then
        pcall(FreezeEntityPosition, frozenEntity, false)
        frozenEntity = 0
    end
    local ped = PlayerPedId()
    if ped ~= 0 then
        pcall(FreezeEntityPosition, ped, false)
        if IsPedInAnyVehicle(ped, false, false, false) then
            local veh = GetVehiclePedIsIn(ped, false)
            if veh and veh ~= 0 then pcall(FreezeEntityPosition, veh, false) end
        end
    end
end

local function driveNpcToCp(npc, targetPt)
    if not npc or npc.ped == 0 or npc.veh == 0 or not targetPt then return end
    local spd = (npc.speed or 50.0) + 0.0
    if type(SetDriverAbility) == 'function' then pcall(SetDriverAbility, npc.ped, 1.0) end
    if type(SetDriverAggressiveness) == 'function' then pcall(SetDriverAggressiveness, npc.ped, 1.0) end
    if type(SetDriverRacingModifier) == 'function' then pcall(SetDriverRacingModifier, npc.ped, 1.0) end
    if type(SetDriveTaskCruiseSpeed) == 'function' then pcall(SetDriveTaskCruiseSpeed, npc.ped, spd) end
    if type(SetDriveTaskMaxCruiseSpeed) == 'function' then pcall(SetDriveTaskMaxCruiseSpeed, npc.ped, spd + 12.0) end
    if type(SetDriveTaskDrivingStyle) == 'function' then pcall(SetDriveTaskDrivingStyle, npc.ped, DRIVE_STYLE_RACING) end

    local ok = false
    if type(TaskVehicleDriveToCoord) == 'function' then
        ok = pcall(
            TaskVehicleDriveToCoord,
            npc.ped, npc.veh,
            targetPt.x + 0.0, targetPt.y + 0.0, targetPt.z + 0.0,
            spd, 0, npc.modelHash or 0, DRIVE_STYLE_RACING, 12.0, 20.0
        )
    end
    if not ok and type(TaskVehicleDriveStraightToPoint) == 'function' then
        pcall(TaskVehicleDriveStraightToPoint, npc.ped, npc.veh, targetPt.x + 0.0, targetPt.y + 0.0, targetPt.z + 0.0, spd, 0, false)
    end
end

local function cleanupRaceState(hideUi)
    unfreezeAll()
    cleanupNpcs()
    clearMarkers(markers)
    clearBlip(currentBlip)
    currentBlip = nil
    if playerSpawnedVeh ~= 0 then
        local ped = PlayerPedId()
        local inside = (ped ~= 0 and IsPedInAnyVehicle(ped, false, false, false) and GetVehiclePedIsIn(ped, false) == playerSpawnedVeh)
        if not inside then
            deleteEntitySafe(playerSpawnedVeh)
        end
        playerSpawnedVeh = 0
    end
    race = nil
    topRank = {}
    if hideUi then
        nui({ type = 'hide' })
        nuiWasShown = false
    end
end

local function teleportAndPrepareGrid(data)
    local ped = PlayerPedId()
    if ped == 0 or not data.grid then return end
    local g = data.grid
    local x, y, z = g.x + 0.0, g.y + 0.0, g.z + 0.0
    local hDeg = (g.heading or 0.0) + 0.0
    RequestCollisionAtCoord(x, y, z)

    local ent = activeEntity()
    -- Se o jogador estiver a pe, spawna um supercarro no grid automaticamente (estilo modo historia)
    if ent == ped then
        local veh = spawnRaceCar('emerus', x, y, z, hDeg, 'RACE')
        if veh ~= 0 then
            playerSpawnedVeh = veh
            if type(SetPedIntoVehicle) == 'function' then
                pcall(SetPedIntoVehicle, ped, veh, -1)
                Wait(120)
            end
            ent = veh
        end
    end

    SetEntityCoords(ent, x, y, z)
    SetEntityHeading(ent, hDeg)
    if ent ~= ped and type(SetVehicleEngineOn) == 'function' then
        pcall(SetVehicleEngineOn, ent, true, true, false)
    end
    pcall(FreezeEntityPosition, ent, true)
    frozenEntity = ent

    -- Spawna NPCs adversarios nos demais slots do grid (host gerencia a IA)
    if data.isHost and type(data.npcs) == 'table' and #data.npcs > 0 then
        cleanupNpcs()
        for _, n in ipairs(data.npcs) do
            local ng = n.grid
            if ng then
                RequestCollisionAtCoord(ng.x + 0.0, ng.y + 0.0, ng.z + 0.0)
                local veh, modelHash = spawnRaceCar(n.veh, ng.x, ng.y, ng.z, ng.heading, n.plate)
                if veh ~= 0 then
                    SetEntityHeading(veh, (ng.heading or 0.0) + 0.0)
                    pcall(FreezeEntityPosition, veh, true)
                    local npcPed = spawnPedSafe(n.ped, ng.x, ng.y, ng.z + 1.0, ng.heading)
                    if npcPed ~= 0 then
                        if type(SetPedIntoVehicle) == 'function' then
                            pcall(SetPedIntoVehicle, npcPed, veh, -1)
                        end
                        if type(SetBlockingOfNonTemporaryEvents) == 'function' then
                            pcall(SetBlockingOfNonTemporaryEvents, npcPed, true)
                        end
                        if type(SetEntityAsMissionEntity) == 'function' then
                            pcall(SetEntityAsMissionEntity, veh, true, true)
                            pcall(SetEntityAsMissionEntity, npcPed, true, true)
                        end
                        npcEntities[n.id] = {
                            id = n.id,
                            name = n.name,
                            ped = npcPed,
                            veh = veh,
                            modelHash = modelHash,
                            speed = n.speed or 50.0,
                            cp = (#race.points >= 2) and 2 or 1,
                            lap = 1,
                            finished = false,
                            lastPos = { x = ng.x, y = ng.y, z = ng.z },
                            stuckTicks = 0,
                        }
                    else
                        deleteEntitySafe(veh)
                    end
                end
            end
        end
    end
end

-- Eventos do servidor
RegisterNetEvent('vimp_race:triggers', function(list)
    clearTriggerVisuals()
    clearTriggerBlips()
    triggers = type(list) == 'table' and list or {}
    for _, t in ipairs(triggers) do
        local b = addBlipSafe(t.x, t.y, t.z, 1.1, 'Corrida: ' .. tostring(t.name))
        if b then triggerBlips[t.index] = b end
    end
end)

RegisterNetEvent('vimp_race:joined', function(data)
    cleanupRaceState(false)
    clearTriggerVisuals()
    promptActiveIdx = nil
    race = {
        id = data.raceId,
        name = data.name or 'Corrida',
        points = data.points or {},
        totalCp = data.totalCp or 0,
        laps = data.laps or 1,
        lap = 1,
        cp = ((#(data.points or {})) >= 2) and 2 or 1,
        state = data.state or 'lobby',
        isHost = data.isHost == true,
        pos = data.slot or 1,
        total = data.racers or 1,
        plannedNpcs = data.plannedNpcs or 0,
        clientStartMs = 0,
        finished = false,
        finishMs = 0,
    }
    refreshRaceMarkers()
    nui({
        type = 'lobby',
        name = race.name,
        racers = race.total,
        plannedNpcs = race.plannedNpcs,
        laps = race.laps,
        totalCp = race.totalCp,
        isHost = race.isHost,
    })
    nuiWasShown = true
end)

RegisterNetEvent('vimp_race:prepare', function(data)
    if not race or race.id ~= data.raceId then return end
    race.state = 'countdown'
    race.cp = (#race.points >= 2) and 2 or 1
    race.lap = 1
    race.pos = data.pos or race.pos
    race.total = data.total or race.total
    race.laps = data.laps or race.laps
    race.isHost = data.isHost == true
    race.finished = false
    refreshRaceMarkers()
    nui({
        type = 'countdown',
        value = 'PREP',
        pos = race.pos,
        total = race.total,
        name = race.name,
    })
    CreateThread(function()
        teleportAndPrepareGrid(data)
    end)
end)

RegisterNetEvent('vimp_race:countdown', function(n)
    nui({
        type = 'countdown',
        value = tostring(n),
    })
end)

RegisterNetEvent('vimp_race:go', function()
    if not race then return end
    race.state = 'racing'
    race.clientStartMs = GetGameTimer()
    unfreezeAll()
    for _, npc in pairs(npcEntities) do
        if npc.veh and npc.veh ~= 0 then
            pcall(FreezeEntityPosition, npc.veh, false)
            local targetPt = race.points[npc.cp]
            if targetPt then driveNpcToCp(npc, targetPt) end
        end
    end
    nui({ type = 'countdown', value = 'GO' })
    refreshRaceMarkers()
end)

RegisterNetEvent('vimp_race:nextCp', function(cp, lap)
    if not race then return end
    race.cp = cp
    if lap then race.lap = lap end
    nui({ type = 'checkpoint', lap = race.lap, laps = race.laps })
    refreshRaceMarkers()
end)

RegisterNetEvent('vimp_race:npcNextCp', function(npcId, cont, nextCp, nextLap)
    local npc = npcEntities[tostring(npcId)]
    if not npc or not race then return end
    if not cont then
        npc.finished = true
        return
    end
    npc.cp = nextCp
    npc.lap = nextLap
    local pt = race.points[npc.cp]
    if pt then driveNpcToCp(npc, pt) end
end)

RegisterNetEvent('vimp_race:ranks', function(data)
    if not race then return end
    race.pos = data.pos or race.pos
    race.total = data.total or race.total
    if type(data.top) == 'table' then topRank = data.top end
end)

RegisterNetEvent('vimp_race:finished', function(pos, total, ms, isRecord)
    if not race then return end
    race.finished = true
    race.finishMs = ms or 0
    race.pos = pos or race.pos
    race.total = total or race.total
    clearMarkers(markers)
    clearBlip(currentBlip)
    currentBlip = nil
    nui({
        type = 'finish',
        title = ('%do LUGAR'):format(race.pos),
        subtitle = race.name,
        pos = race.pos,
        total = race.total,
        finishMs = race.finishMs,
        isRecord = isRecord == true,
        summary = topRank,
    })
end)

RegisterNetEvent('vimp_race:done', function(data)
    if data and type(data.summary) == 'table' then
        nui({
            type = 'finish',
            title = 'FIM DA CORRIDA',
            subtitle = tostring(data.name or 'Corrida'),
            summary = data.summary,
        })
    end
    cleanupRaceState(false)
end)

RegisterNetEvent('vimp_race:stop', function()
    cleanupRaceState(true)
end)

-- Waypoint e criador de pista
RegisterNetEvent('vimp_race:askWp', function()
    local ped = PlayerPedId()
    if ped == 0 then
        return TriggerServerEvent('vimp_race:wpResult', false, 0, 0, 0, 0, 0, 0, 'Personagem nao carregado ainda.')
    end
    local wpActive = false
    if type(IsWaypointActive) == 'function' then
        local ok, a = pcall(IsWaypointActive)
        if ok and a then wpActive = true end
    end
    if not wpActive then
        return TriggerServerEvent('vimp_race:wpResult', false, 0, 0, 0, 0, 0, 0, 'Marque um ponto no mapa (waypoint) antes de usar /corrida wp.')
    end
    local okW, wx, wy, wz = pcall(GetWaypointCoords)
    if not okW or not wx then
        return TriggerServerEvent('vimp_race:wpResult', false, 0, 0, 0, 0, 0, 0, 'Nao consegui ler o waypoint do mapa.')
    end
    if type(wx) == 'table' or type(wx) == 'userdata' then
        local v = wx
        wx, wy, wz = v.x, v.y, v.z or 0.0
    end
    if (not wz or wz == 0.0) and type(GetGroundZFor_3dCoord) == 'function' then
        local okG, found, gz = pcall(GetGroundZFor_3dCoord, wx + 0.0, wy + 0.0, 200.0)
        if okG and found and gz and gz > -50.0 then wz = gz end
    end
    local c = GetEntityCoords(ped)
    TriggerServerEvent('vimp_race:wpResult', true, c.x, c.y, c.z, wx, wy, wz or c.z, '')
end)

RegisterNetEvent('vimp_race:askPoint', function()
    local ent = activeEntity()
    if ent == 0 then return end
    local c = GetEntityCoords(ent)
    TriggerServerEvent('vimp_race:pointResult', c.x, c.y, c.z)
end)

RegisterNetEvent('vimp_race:builderSync', function(_, points)
    clearMarkers(builderMarkers)
    if type(points) ~= 'table' then return end
    for i, pt in ipairs(points) do
        local col = (i == 1) and 'COLOR_GREEN' or ((i == #points) and 'COLOR_PINK' or 'COLOR_YELLOW')
        local m = spawnMarker(pt, 1.4, 0.0, 3.6, col, 220)
        if m then builderMarkers[#builderMarkers + 1] = m end
    end
end)

RegisterNetEvent('vimp_race:builderClear', function()
    clearMarkers(builderMarkers)
end)

-- Thread de pontos de inicio na rua + organizador NPC + tecla E
CreateThread(function()
    Wait(2500)
    TriggerServerEvent('vimp_race:reqTriggers')
    while true do
        if not race and #triggers > 0 then
            local ent = activeEntity()
            if ent ~= 0 then
                local c = GetEntityCoords(ent)
                local nearest = nil
                local nearestDist = 999999.0
                for _, t in ipairs(triggers) do
                    local d = dist2d(c, t)
                    if d <= TRIGGER_DRAW_DIST then
                        if not triggerMarkers[t.index] then
                            triggerMarkers[t.index] = spawnMarker(t, 1.6, t.heading, 4.4, 'COLOR_PINK', 225)
                        end
                    elseif triggerMarkers[t.index] then
                        pcall(DeleteWorldMarker, triggerMarkers[t.index])
                        triggerMarkers[t.index] = nil
                    end
                    if d <= TRIGGER_NPC_DIST then
                        if not triggerPeds[t.index] then
                            local rad = math.rad((t.heading or 0.0) + 90.0)
                            local ox, oy = t.x + math.cos(rad) * 4.5, t.y + math.sin(rad) * 4.5
                            triggerPeds[t.index] = spawnPedSafe('cs_amb_race_organizer', ox, oy, t.z, (t.heading or 0.0) + 180.0)
                        end
                    elseif triggerPeds[t.index] then
                        deleteEntitySafe(triggerPeds[t.index])
                        triggerPeds[t.index] = nil
                    end
                    if d < nearestDist then
                        nearestDist = d
                        nearest = t
                    end
                end

                if nearest and nearestDist <= TRIGGER_USE_DIST then
                    if promptActiveIdx ~= nearest.index then
                        promptActiveIdx = nearest.index
                        nui({
                            type = 'prompt',
                            name = nearest.name,
                            checkpoints = nearest.checkpoints,
                            laps = nearest.laps or 1,
                            recordText = nearest.recordText,
                        })
                        nuiWasShown = true
                    end
                    if type(IsRawKeyPressed) == 'function' and IsRawKeyPressed(VK_E) then
                        TriggerServerEvent('vimp_race:startAtTrigger', nearest.index)
                        Wait(500)
                    end
                    Wait(0)
                else
                    if promptActiveIdx ~= nil then
                        promptActiveIdx = nil
                        nui({ type = 'hidePrompt' })
                    end
                    Wait(350)
                end
            else
                Wait(500)
            end
        else
            if promptActiveIdx ~= nil then
                promptActiveIdx = nil
                nui({ type = 'hidePrompt' })
            end
            Wait(600)
        end
    end
end)

-- Thread de checkpoints do jogador + IA dos NPCs adversarios
CreateThread(function()
    local lastProgress = 0
    local lastNpcTick = 0
    while true do
        if race and race.state == 'racing' then
            local now = GetGameTimer()
            if not race.finished then
                local ent = activeEntity()
                local pt = race.points[race.cp]
                if ent ~= 0 and pt then
                    local c = GetEntityCoords(ent)
                    local d2 = dist2d(c, pt)
                    local dz = math.abs((c.z or 0.0) - (pt.z or 0.0))
                    if d2 <= CP_RADIUS and dz <= CP_Z_TOL then
                        TriggerServerEvent('vimp_race:hitCp', race.id, race.cp, race.lap)
                        Wait(250)
                    elseif now - lastProgress >= 350 then
                        lastProgress = now
                        TriggerServerEvent('vimp_race:progress', race.id, race.cp, race.lap, d2)
                    end
                end
            end

            -- Host monitora progresso e anti-travamento dos NPCs
            if race.isHost and now - lastNpcTick >= 400 then
                lastNpcTick = now
                for id, npc in pairs(npcEntities) do
                    if not npc.finished and npc.veh ~= 0 and DoesEntityExist(npc.veh) then
                        local nc = GetEntityCoords(npc.veh)
                        local pt = race.points[npc.cp]
                        if pt then
                            local d2 = dist2d(nc, pt)
                            if d2 <= (CP_RADIUS + 4.0) then
                                TriggerServerEvent('vimp_race:npcHitCp', race.id, id, npc.cp, npc.lap)
                            else
                                TriggerServerEvent('vimp_race:npcProgress', race.id, id, npc.cp, npc.lap, d2)
                                local moved = dist2d(nc, npc.lastPos)
                                npc.lastPos = { x = nc.x, y = nc.y, z = nc.z }
                                if moved < 1.2 then
                                    npc.stuckTicks = (npc.stuckTicks or 0) + 1
                                    if npc.stuckTicks >= 8 then
                                        npc.stuckTicks = 0
                                        driveNpcToCp(npc, pt)
                                    end
                                else
                                    npc.stuckTicks = 0
                                end
                            end
                        end
                    end
                end
            end
            Wait(80)
        else
            Wait(300)
        end
    end
end)

-- Thread de atualizacao da HUD NUI
CreateThread(function()
    while true do
        if race and (race.state == 'racing' or race.state == 'countdown') then
            local now = GetGameTimer()
            local ent = activeEntity()
            local pt = race.points[race.cp]
            local dist = 0.0
            local arrowDeg = 0.0
            if not race.finished and ent ~= 0 and pt then
                local c = GetEntityCoords(ent)
                dist = dist2d(c, pt)
                local wanted = dirHeading(c, pt)
                local cur = headingDegOf(ent)
                arrowDeg = ((cur - wanted + 540.0) % 360.0) - 180.0
            end
            local elapsed = (race.state == 'racing') and (race.finished and race.finishMs or (now - race.clientStartMs)) or 0
            nui({
                type = 'hud',
                name = race.name,
                state = race.state,
                pos = race.pos,
                total = race.total,
                cp = math.min(race.cp, race.totalCp),
                totalCp = race.totalCp,
                lap = race.lap,
                laps = race.laps,
                elapsedMs = elapsed,
                dist = dist,
                arrowDeg = arrowDeg,
                finished = race.finished,
                top = topRank,
            })
            nuiWasShown = true
            Wait(100)
        elseif race and race.state == 'lobby' then
            nui({
                type = 'lobby',
                name = race.name,
                racers = race.total,
                plannedNpcs = race.plannedNpcs,
                laps = race.laps,
                totalCp = race.totalCp,
                isHost = race.isHost,
            })
            nuiWasShown = true
            Wait(350)
        else
            Wait(350)
        end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        cleanupRaceState(true)
        clearTriggerVisuals()
        clearTriggerBlips()
        clearMarkers(builderMarkers)
    end
end)
