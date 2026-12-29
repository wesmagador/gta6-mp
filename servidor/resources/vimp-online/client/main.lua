-- vimp-online (client): sincroniza HUD (GTA$, nivel, RP, bonus semanal) e entrega veiculos da garagem.

local FALLBACK_CAR_KEY = 0xC5DFEB180225A12A
local lastGarageVeh = 0

local function nui(msg)
    if type(SendNUIMessage) == 'function' then
        pcall(SendNUIMessage, msg)
    end
end

local function deleteEntitySafe(ent)
    if not ent or ent == 0 then return end
    if type(DeleteVehicle) == 'function' then pcall(DeleteVehicle, ent) end
    if type(DeleteEntity) == 'function' then pcall(DeleteEntity, ent) end
end

local function headingDegOf(ent)
    local h = GetEntityHeading(ent) or 0.0
    if math.abs(h) <= 6.2832 + 0.01 then h = math.deg(h) end
    return (h + 360.0) % 360.0
end

CreateThread(function()
    Wait(2000)
    TriggerServerEvent('vimp_online:ready')
end)

RegisterNetEvent('vimp_online:profile', function(data)
    if type(data) ~= 'table' then return end
    nui({
        type = 'profile',
        cash = data.cash or 0,
        rp = data.rp or 0,
        level = data.level or 1,
        nextRp = data.nextRp or 800,
        bonusBadge = data.bonusBadge or '',
    })
end)

RegisterNetEvent('vimp_online:rewardToast', function(data)
    if type(data) ~= 'table' then return end
    nui({
        type = 'reward',
        cash = data.cash or 0,
        rp = data.rp or 0,
        reason = data.reason or '',
        tag = data.tag or '',
        levelUp = data.levelUp == true,
        level = data.level or 1,
    })
end)

RegisterNetEvent('vimp_online:spawnGarageCar', function(model, _, plate)
    CreateThread(function()
        local ped = PlayerPedId()
        if ped == 0 or type(CreateVehicle) ~= 'function' then return end
        if lastGarageVeh ~= 0 then
            deleteEntitySafe(lastGarageVeh)
            lastGarageVeh = 0
        end
        local c = GetEntityCoords(ped)
        local h = headingDegOf(ped)
        local rad = math.rad(h)
        local sx = c.x - math.sin(rad) * 4.5
        local sy = c.y + math.cos(rad) * 4.5
        local sz = c.z + 0.6

        local key = FALLBACK_CAR_KEY
        if type(GetModelKey) == 'function' then
            local ok, k = pcall(GetModelKey, model)
            if ok and k and k ~= 0 then key = k end
        end
        RequestCollisionAtCoord(sx, sy, sz)
        local ok, veh = pcall(CreateVehicle, key, sx, sy, sz, h, plate or 'ONLINE')
        if (not ok or not veh or veh == 0) and key ~= FALLBACK_CAR_KEY then
            ok, veh = pcall(CreateVehicle, FALLBACK_CAR_KEY, sx, sy, sz, h, plate or 'ONLINE')
        end
        if ok and veh and veh ~= 0 then
            lastGarageVeh = veh
            if type(SetVehicleOnGroundProperly) == 'function' then pcall(SetVehicleOnGroundProperly, veh) end
            if type(SetVehicleEngineOn) == 'function' then pcall(SetVehicleEngineOn, veh, true, true, false) end
            if type(SetPedIntoVehicle) == 'function' then pcall(SetPedIntoVehicle, ped, veh, -1) end
        end
    end)
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        if lastGarageVeh ~= 0 then
            deleteEntitySafe(lastGarageVeh)
            lastGarageVeh = 0
        end
        nui({ type = 'hide' })
    end
end)
