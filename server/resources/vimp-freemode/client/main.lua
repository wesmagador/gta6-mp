-- vimp-freemode (client): marcadores 3D, blips, alvo NPC, pontuacao em tempo real e Contra o Relogio solo.

local MARKER_CHEVRON = 0x0C5B4035
local FALLBACK_CAR_KEY = 0xC5DFEB180225A12A

local ev = nil
local markers = {}
local blips = {}
local targetPed = 0
local targetVeh = 0
local lastBodyHp = nil
local cleanStreak = 0
local bestSpeed = 0
local bestStreak = 0
local lastEvKey = ''

local tt = nil
local ttCp = 1
local ttStartMs = 0
local ttMarker = nil
local ttBlip = nil

local function nui(msg)
    if type(SendNUIMessage) == 'function' then pcall(SendNUIMessage, msg) end
end

local function clearMarkers()
    if type(DeleteWorldMarker) == 'function' then
        for i = #markers, 1, -1 do
            if markers[i] then pcall(DeleteWorldMarker, markers[i]) end
            markers[i] = nil
        end
    else
        markers = {}
    end
end

local function safeRemoveBlip(b)
    if not b or b == 0 or type(RemoveBlip) ~= 'function' then return end
    if type(Citizen) == 'table' and type(Citizen.PointerValueIntInitialized) == 'function' then
        pcall(RemoveBlip, Citizen.PointerValueIntInitialized(b))
    else
        pcall(RemoveBlip, b)
    end
end

local function clearBlips()
    for i = #blips, 1, -1 do
        safeRemoveBlip(blips[i])
        blips[i] = nil
    end
end

local function clearTarget()
    if targetPed ~= 0 then
        if type(DeletePed) == 'function' then pcall(DeletePed, targetPed) end
        if type(DeleteEntity) == 'function' then pcall(DeleteEntity, targetPed) end
        targetPed = 0
    end
    if targetVeh ~= 0 then
        if type(DeleteVehicle) == 'function' then pcall(DeleteVehicle, targetVeh) end
        if type(DeleteEntity) == 'function' then pcall(DeleteEntity, targetVeh) end
        targetVeh = 0
    end
end

local function spawnMarker(x, y, z, scale, color, alpha)
    if type(CreateWorldMarker) ~= 'function' then return nil end
    local ok, h = pcall(CreateWorldMarker, MARKER_CHEVRON, x + 0.0, y + 0.0, z + 1.6, 0.0, 0.0, 0.0, scale + 0.0, scale + 0.0, scale + 0.0, color, alpha or 220)
    if ok and h and h ~= false then return h end
    return nil
end

local function addBlip(x, y, z, scale, name)
    if type(BlipAddForCoords) ~= 'function' then return nil end
    for _, style in ipairs({ 0x733B2524, 0x63351D54 }) do
        local ok, h = pcall(BlipAddForCoords, style, x + 0.0, y + 0.0, z + 0.0)
        if ok and h and h ~= 0 then
            if type(SetBlipScale) == 'function' then pcall(SetBlipScale, h, (scale or 1.2) + 0.0) end
            if name and type(SetBlipCustomName) == 'function' then pcall(SetBlipCustomName, h, name) end
            return h
        end
    end
    return nil
end

local function dist2d(a, b)
    local dx = (a.x or 0.0) - (b.x or 0.0)
    local dy = (a.y or 0.0) - (b.y or 0.0)
    return math.sqrt(dx * dx + dy * dy)
end

local function rebuildEventVisuals()
    clearMarkers()
    clearBlips()
    if not ev then return end
    if (ev.kind == 'rei' or ev.kind == 'combate') and ev.zone then
        local col = (ev.kind == 'rei') and 'COLOR_YELLOW' or 'COLOR_RED'
        local m = spawnMarker(ev.zone.x, ev.zone.y, ev.zone.z, 6.0, col, 225)
        if m then markers[#markers + 1] = m end
        local b = addBlip(ev.zone.x, ev.zone.y, ev.zone.z, 1.3, ev.title)
        if b then blips[#blips + 1] = b end
    elseif ev.kind == 'carga' then
        if not ev.carrier and ev.zone then
            local m = spawnMarker(ev.zone.x, ev.zone.y, ev.zone.z, 5.2, 'COLOR_GREEN', 240)
            if m then markers[#markers + 1] = m end
            local b = addBlip(ev.zone.x, ev.zone.y, ev.zone.z, 1.3, 'Carga')
            if b then blips[#blips + 1] = b end
        elseif ev.dropoff then
            local m = spawnMarker(ev.dropoff.x, ev.dropoff.y, ev.dropoff.z, 5.5, 'COLOR_YELLOW', 240)
            if m then markers[#markers + 1] = m end
            local b = addBlip(ev.dropoff.x, ev.dropoff.y, ev.dropoff.z, 1.4, 'Entrega da Carga')
            if b then blips[#blips + 1] = b end
        end
    elseif ev.kind == 'alvo' and ev.zone then
        local m = spawnMarker(ev.zone.x, ev.zone.y, ev.zone.z, 5.0, 'COLOR_RED', 230)
        if m then markers[#markers + 1] = m end
        local b = addBlip(ev.zone.x, ev.zone.y, ev.zone.z, 1.4, 'Alvo Prioritario')
        if b then blips[#blips + 1] = b end
    elseif ev.kind == 'checkpoints' and type(ev.checkpoints) == 'table' then
        for _, cp in ipairs(ev.checkpoints) do
            if not cp.taken then
                local m = spawnMarker(cp.x, cp.y, cp.z, 4.4, 'COLOR_YELLOW', 215)
                if m then markers[#markers + 1] = m end
                local b = addBlip(cp.x, cp.y, cp.z, 0.9, 'CP')
                if b then blips[#blips + 1] = b end
            end
        end
    end
end

local function spawnTargetAi()
    clearTarget()
    if not ev or ev.kind ~= 'alvo' or not ev.zone then return end
    CreateThread(function()
        local x, y, z = ev.zone.x + 0.0, ev.zone.y + 0.0, ev.zone.z + 0.6
        RequestCollisionAtCoord(x, y, z)
        local key = FALLBACK_CAR_KEY
        if type(GetModelKey) == 'function' then
            local ok, k = pcall(GetModelKey, 'gauntlet4')
            if ok and k and k ~= 0 then key = k end
        end
        local okV, veh = pcall(CreateVehicle, key, x, y, z, 0.0, 'ALVO')
        if okV and veh and veh ~= 0 then
            targetVeh = veh
            if type(SetVehicleEngineOn) == 'function' then pcall(SetVehicleEngineOn, veh, true, true, false) end
            if type(CreatePed) == 'function' then
                local okP, ped = pcall(CreatePed, 0, 'cs_abe_gonzales', x, y, z + 1.0, 0.0, false, false)
                if okP and ped and ped ~= 0 then
                    targetPed = ped
                    if type(SetPedIntoVehicle) == 'function' then pcall(SetPedIntoVehicle, ped, veh, -1) end
                    if type(TaskVehicleDriveWander) == 'function' then pcall(TaskVehicleDriveWander, ped, veh, 38.0, 786603) end
                end
            end
        end
    end)
end

local function clearTtVisuals()
    if ttMarker and type(DeleteWorldMarker) == 'function' then pcall(DeleteWorldMarker, ttMarker) end
    ttMarker = nil
    if ttBlip then safeRemoveBlip(ttBlip) end
    ttBlip = nil
end

local function refreshTtVisuals()
    clearTtVisuals()
    if not tt then return end
    local pt = tt.points[ttCp]
    if not pt then return end
    local fin = (ttCp == #tt.points)
    ttMarker = spawnMarker(pt.x, pt.y, pt.z, fin and 6.0 or 4.8, fin and 'COLOR_GREEN' or 'COLOR_PINK', 240)
    ttBlip = addBlip(pt.x, pt.y, pt.z, 1.3, fin and 'Chegada TT' or 'CP Time Trial')
end

RegisterNetEvent('vimp_fm:sync', function(data)
    if type(data) ~= 'table' then return end
    local key = tostring(data.kind) .. ':' .. tostring(data.carrier or '') .. ':' .. tostring(data.checkpoints and #data.checkpoints or 0)
    local cpCount = 0
    if type(data.checkpoints) == 'table' then
        for _, c in ipairs(data.checkpoints) do if not c.taken then cpCount = cpCount + 1 end end
    end
    key = key .. ':' .. tostring(cpCount)
    local isNewKind = (not ev or ev.kind ~= data.kind)
    ev = data
    if isNewKind then
        bestSpeed = 0
        bestStreak = 0
        cleanStreak = 0
        lastBodyHp = nil
        if ev.kind == 'alvo' then
            local myId = nil
            if type(GetPlayerServerId) == 'function' and type(PlayerId) == 'function' then
                local ok, sid = pcall(GetPlayerServerId, PlayerId())
                if ok then myId = sid end
            end
            if ev.host and myId and ev.host == myId then
                spawnTargetAi()
            end
        else
            clearTarget()
        end
        nui({ type = 'chime' })
    end
    if key ~= lastEvKey or ev.kind == 'alvo' then
        lastEvKey = key
        rebuildEventVisuals()
    end
end)

-- O HUD do online (vimp-online) pergunta enquanto esta na tela.
AddEventHandler('vimp_online:hudAsk', function()
    TriggerEvent('vimp_online:hudEvent', ev and {
        title = ev.title,
        objective = ev.objective,
        remaining = ev.remaining,
        top = ev.top,
        unit = ev.unit,
    } or nil)
end)

RegisterNetEvent('vimp_fm:end', function()
    ev = nil
    lastEvKey = ''
    clearMarkers()
    clearBlips()
    clearTarget()
end)

RegisterNetEvent('vimp_fm:ttStart', function(trial, doTp)
    tt = trial
    ttCp = (trial and #trial.points >= 2) and 2 or 1
    ttStartMs = GetGameTimer()
    refreshTtVisuals()
    if doTp and trial and trial.points[1] then
        local p = trial.points[1]
        local ped = PlayerPedId()
        local ent = ped
        if ped ~= 0 and IsPedInAnyVehicle(ped, false, false, false) then
            local veh = GetVehiclePedIsIn(ped, false)
            if veh and veh ~= 0 then ent = veh end
        end
        if ent ~= 0 then
            RequestCollisionAtCoord(p.x + 0.0, p.y + 0.0, p.z + 0.5)
            SetEntityCoords(ent, p.x + 0.0, p.y + 0.0, p.z + 0.5)
        end
    end
end)

RegisterNetEvent('vimp_fm:ttStop', function()
    tt = nil
    clearTtVisuals()
    nui({ type = 'hideTT' })
end)

-- Loop de logica de eventos e Contra o Relogio
CreateThread(function()
    local lastScoreTick = 0
    local lastTargetSync = 0
    while true do
        local now = GetGameTimer()
        local ped = PlayerPedId()
        if ped ~= 0 and ev then
            local pos = GetEntityCoords(ped)
            local inVeh = IsPedInAnyVehicle(ped, false, false, false)
            local veh = inVeh and GetVehiclePedIsIn(ped, false) or 0

            if ev.kind == 'velocidade' and veh ~= 0 then
                local kmh = (GetEntitySpeed(veh) or 0.0) * 3.6
                if kmh > bestSpeed then
                    bestSpeed = kmh
                    TriggerServerEvent('vimp_fm:score', 'velocidade', kmh)
                end
            elseif ev.kind == 'direcao' and veh ~= 0 then
                local kmh = (GetEntitySpeed(veh) or 0.0) * 3.6
                local hp = (type(GetVehicleBodyHealth) == 'function' and GetVehicleBodyHealth(veh)) or 1.0
                if lastBodyHp and hp < (lastBodyHp - 0.005) then
                    cleanStreak = 0
                end
                lastBodyHp = hp
                if kmh >= 105.0 then
                    cleanStreak = cleanStreak + 1
                    if cleanStreak > bestStreak then
                        bestStreak = cleanStreak
                        TriggerServerEvent('vimp_fm:score', 'direcao', bestStreak)
                    end
                end
            elseif (ev.kind == 'rei' or ev.kind == 'combate') and ev.zone then
                if not IsEntityDead(ped) and dist2d(pos, ev.zone) <= (ev.zone.r or 24.0) and (now - lastScoreTick >= 1000) then
                    lastScoreTick = now
                    TriggerServerEvent('vimp_fm:score', ev.kind, 1)
                end
            elseif ev.kind == 'checkpoints' and type(ev.checkpoints) == 'table' then
                for _, cp in ipairs(ev.checkpoints) do
                    if not cp.taken and dist2d(pos, cp) <= 18.0 then
                        TriggerServerEvent('vimp_fm:cpHit', cp.id)
                        nui({ type = 'chime' })
                        break
                    end
                end
            elseif ev.kind == 'carga' then
                local myId = nil
                if type(GetPlayerServerId) == 'function' and type(PlayerId) == 'function' then
                    local ok, sid = pcall(GetPlayerServerId, PlayerId())
                    if ok then myId = sid end
                end
                if not ev.carrier and ev.zone and dist2d(pos, ev.zone) <= (ev.zone.r or 18.0) then
                    TriggerServerEvent('vimp_fm:cargoPickup')
                    nui({ type = 'chime' })
                elseif ev.carrier and myId and ev.carrier == myId then
                    if IsEntityDead(ped) then
                        TriggerServerEvent('vimp_fm:cargoDrop', pos.x, pos.y, pos.z)
                    elseif ev.dropoff and dist2d(pos, ev.dropoff) <= (ev.dropoff.r or 20.0) then
                        TriggerServerEvent('vimp_fm:cargoDeliver')
                    end
                end
            elseif ev.kind == 'alvo' then
                if targetPed ~= 0 and DoesEntityExist(targetPed) then
                    if IsEntityDead(targetPed) then
                        TriggerServerEvent('vimp_fm:targetKilled')
                        clearTarget()
                    elseif now - lastTargetSync >= 1000 then
                        lastTargetSync = now
                        local tc = GetEntityCoords(targetPed)
                        TriggerServerEvent('vimp_fm:targetPos', tc.x, tc.y, tc.z)
                    end
                end
            end
        end

        if ped ~= 0 and tt then
            local pos = GetEntityCoords(ped)
            local pt = tt.points[ttCp]
            local elapsed = now - ttStartMs
            nui({ type = 'tt', name = tt.name, elapsedMs = elapsed, parMs = tt.parMs, cp = ttCp, total = #tt.points })
            if pt and dist2d(pos, pt) <= 20.0 then
                nui({ type = 'chime' })
                if ttCp >= #tt.points then
                    local finishedId = tt.id
                    tt = nil
                    clearTtVisuals()
                    nui({ type = 'hideTT' })
                    TriggerServerEvent('vimp_fm:ttFinish', finishedId, elapsed)
                else
                    ttCp = ttCp + 1
                    refreshTtVisuals()
                end
            end
        end
        Wait(150)
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        clearMarkers()
        clearBlips()
        clearTarget()
        clearTtVisuals()
        nui({ type = 'hideAll' })
    end
end)
