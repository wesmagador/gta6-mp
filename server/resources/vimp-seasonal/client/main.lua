-- vimp-seasonal (client): colecionaveis 3D, neve real no mapa (SetSnow) e encontro Slasher.

local MARKER_CHEVRON = 0x0C5B4035
local FALLBACK_CAR_KEY = 0xC5DFEB180225A12A

local state = { active = false, spots = {} }
local markers = {}
local blips = {}
local snowEnabled = true
local lastSnowWanted = false
local slasherPed = 0
local slasherVeh = 0

local function nui(msg)
    if type(SendNUIMessage) == 'function' then pcall(SendNUIMessage, msg) end
end

local function safeRemoveBlip(b)
    if not b or type(RemoveBlip) ~= 'function' then return end
    if type(Citizen) == 'table' and type(Citizen.PointerValueIntInitialized) == 'function' then
        pcall(RemoveBlip, Citizen.PointerValueIntInitialized(b))
    else
        pcall(RemoveBlip, b)
    end
end

local function applyMapSnow()
    local wantSnow = (state.active == true and state.id == 'natal' and snowEnabled)
    if type(SetSnow) == 'function' then
        if wantSnow then
            pcall(SetSnow, 1.0)
        elseif lastSnowWanted then
            pcall(SetSnow, 0.0)
        end
    end
    lastSnowWanted = wantSnow
end

local function clearVisuals()
    if type(DeleteWorldMarker) == 'function' then
        for i = #markers, 1, -1 do
            if markers[i] then pcall(DeleteWorldMarker, markers[i]) end
            markers[i] = nil
        end
    else
        markers = {}
    end
    for i = #blips, 1, -1 do
        safeRemoveBlip(blips[i])
        blips[i] = nil
    end
end

local function clearSlasher()
    if slasherPed ~= 0 then
        if type(DeletePed) == 'function' then pcall(DeletePed, slasherPed) end
        if type(DeleteEntity) == 'function' then pcall(DeleteEntity, slasherPed) end
        slasherPed = 0
    end
    if slasherVeh ~= 0 then
        if type(DeleteVehicle) == 'function' then pcall(DeleteVehicle, slasherVeh) end
        if type(DeleteEntity) == 'function' then pcall(DeleteEntity, slasherVeh) end
        slasherVeh = 0
    end
end

local function rebuildVisuals()
    clearVisuals()
    if not state.active or type(state.spots) ~= 'table' then return end
    for _, s in ipairs(state.spots) do
        if type(CreateWorldMarker) == 'function' then
            local ok, h = pcall(CreateWorldMarker, MARKER_CHEVRON, s.x + 0.0, s.y + 0.0, s.z + 1.5, 0.0, 0.0, 0.0, 3.0, 3.0, 3.0, state.color or 'COLOR_GREEN', 225)
            if ok and h and h ~= false then markers[#markers + 1] = h end
        end
        if type(BlipAddForCoords) == 'function' then
            for _, style in ipairs({ 0x733B2524, 0x63351D54 }) do
                local ok, b = pcall(BlipAddForCoords, style, s.x + 0.0, s.y + 0.0, s.z + 0.0)
                if ok and b and b ~= 0 then
                    if type(SetBlipScale) == 'function' then pcall(SetBlipScale, b, 0.9) end
                    if type(SetBlipCustomName) == 'function' then pcall(SetBlipCustomName, b, state.item or 'Colecionavel') end
                    blips[#blips + 1] = b
                    break
                end
            end
        end
    end
end

local function dist2d(a, b)
    local dx = (a.x or 0.0) - (b.x or 0.0)
    local dy = (a.y or 0.0) - (b.y or 0.0)
    return math.sqrt(dx * dx + dy * dy)
end

CreateThread(function()
    Wait(2500)
    TriggerServerEvent('vimp_seasonal:ready')
end)

-- Mantem a neve real do mapa ativa contra resets do worldsync
CreateThread(function()
    while true do
        if state.active == true and state.id == 'natal' and snowEnabled then
            if type(SetSnow) == 'function' then
                pcall(SetSnow, 1.0)
            end
            lastSnowWanted = true
            Wait(1500)
        else
            if lastSnowWanted then
                if type(SetSnow) == 'function' then
                    pcall(SetSnow, 0.0)
                end
                lastSnowWanted = false
            end
            Wait(2000)
        end
    end
end)

RegisterNetEvent('vimp_seasonal:sync', function(data)
    state = (type(data) == 'table') and data or { active = false }
    rebuildVisuals()
    applyMapSnow()
    nui({
        type = 'theme',
        active = state.active == true,
        name = state.name or '',
        item = state.item or '',
        done = state.done or 0,
        total = state.total or 10,
    })
end)

RegisterNetEvent('vimp_seasonal:slasher', function()
    clearSlasher()
    CreateThread(function()
        local ped = PlayerPedId()
        if ped == 0 or type(CreateVehicle) ~= 'function' then return end
        local c = GetEntityCoords(ped)
        local sx, sy, sz = c.x + 48.0, c.y + 48.0, c.z + 0.6
        RequestCollisionAtCoord(sx, sy, sz)
        local key = FALLBACK_CAR_KEY
        if type(GetModelKey) == 'function' then
            local ok, k = pcall(GetModelKey, 'gauntlet4')
            if ok and k and k ~= 0 then key = k end
        end
        local okV, veh = pcall(CreateVehicle, key, sx, sy, sz, 0.0, 'GHOST')
        if okV and veh and veh ~= 0 then
            slasherVeh = veh
            if type(SetVehicleEngineOn) == 'function' then pcall(SetVehicleEngineOn, veh, true, true, false) end
            if type(CreatePed) == 'function' then
                local okP, sp = pcall(CreatePed, 0, 'cs_abe_gonzales', sx, sy, sz + 1.0, 0.0, false, false)
                if okP and sp and sp ~= 0 then
                    slasherPed = sp
                    if type(SetPedIntoVehicle) == 'function' then pcall(SetPedIntoVehicle, sp, veh, -1) end
                    if type(TaskVehicleDriveToCoord) == 'function' then
                        pcall(TaskVehicleDriveToCoord, sp, veh, c.x, c.y, c.z, 40.0, 0, key, 786603, 10.0, 15.0)
                    end
                end
            end
        end
        local deadline = GetGameTimer() + 45000
        while GetGameTimer() < deadline do
            Wait(1000)
            if slasherPed ~= 0 and DoesEntityExist(slasherPed) and IsEntityDead(slasherPed) then
                TriggerServerEvent('vimp_seasonal:slasherWin')
                clearSlasher()
                return
            end
            if ped ~= 0 and IsEntityDead(ped) then
                clearSlasher()
                return
            end
        end
        if slasherPed ~= 0 then
            TriggerServerEvent('vimp_seasonal:slasherWin')
            clearSlasher()
        end
    end)
end)

local function toggleSnow()
    snowEnabled = not snowEnabled
    applyMapSnow()
    TriggerEvent('chat:addMessage', {
        args = { 'sazonal', snowEnabled and 'Neve no mapa: LIGADA.' or 'Neve no mapa: DESLIGADA.' }
    })
    nui({
        type = 'theme',
        active = state.active == true,
        name = state.name or '',
        item = state.item or '',
        done = state.done or 0,
        total = state.total or 10,
    })
end

RegisterCommand('neve', toggleSnow, false)
RegisterCommand('efeitos', toggleSnow, false)

-- Deteccao de coleta
CreateThread(function()
    while true do
        if state.active and type(state.spots) == 'table' and #state.spots > 0 then
            local ped = PlayerPedId()
            if ped ~= 0 then
                local pos = GetEntityCoords(ped)
                for _, s in ipairs(state.spots) do
                    if dist2d(pos, s) <= 16.0 then
                        TriggerServerEvent('vimp_seasonal:collect', s.id)
                        Wait(600)
                        break
                    end
                end
            end
            Wait(250)
        else
            Wait(800)
        end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        clearVisuals()
        clearSlasher()
        if type(SetSnow) == 'function' then pcall(SetSnow, 0.0) end
        lastSnowWanted = false
        nui({ type = 'hide' })
    end
end)
