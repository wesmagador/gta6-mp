local busy = false
local blips = {}
local lastGroundFixMs = {}
local lastJumpMs = {}
local configuredPeds = {}
local remoteOwnedVehs = {}
local preventShuffleActive = false
local lastSeatYieldMs = 0
local lastSweepMs = 0
local simMs = 0

local passVeh = 0
local passLastPos = nil
local passLastMs = 0
local passSmoothSpeed = 0.0

local function nowMs()
    if GetGameTimer then
        local ok, t = pcall(GetGameTimer)
        if ok and t and t > 0 then return t end
    end
    return simMs
end

local function clamp(v, lo, hi)
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local function sanitizeName(s)
    local n = tostring(s or 'Player')
    n = n:gsub('[,;|\r\n]', ' ')
    return n
end

local function requestTeleport(targetId)
    if busy then return end
    busy = true
    SetTimeout(1000, function()
        busy = false
    end)
    TriggerServerEvent('tpamigo:request', targetId)
end

-- Fallback chat command (F4 interactive menu is handled by ViMPPlus.asi)
RegisterCommand('tpamigo', function(_, args)
    requestTeleport(args and tonumber(args[1]) or nil)
end, false)

RegisterCommand('hora', function(_, args)
    local hr = args and tonumber(args[1]) or nil
    if hr then
        TriggerServerEvent('tpamigo:sethour', hr)
    end
end, false)

CreateThread(function()
    Wait(1000)
    TriggerServerEvent('tpamigo:syncme')
end)

RegisterNetEvent('tpamigo:clock', function(h, m, s)
    if not SetClockTime then return end
    local okH, curH = pcall(GetClockHours)
    local okM, curM = pcall(GetClockMinutes)
    if not okH or not okM or curH ~= h or math.abs(curM - m) >= 2 then
        pcall(SetClockTime, h, m, s or 0, false)
    end
end)

RegisterNetEvent('tpamigo:result', function(ok, name, x, y, z)
    if not ok then
        print('[tp-amigo] ' .. tostring(name))
        return
    end

    local ped = PlayerPedId()
    local ent = ped
    local okInVeh, inVeh = pcall(IsPedInAnyVehicle, ped, false, false, false)
    if okInVeh and inVeh then
        local okVeh, veh = pcall(GetVehiclePedIsUsing, ped, false)
        if okVeh and veh and veh ~= 0 then
            ent = veh
        end
    end

    local dest = vector3(x + 2.5, y + 2.5, z + 1.2)
    CreateThread(function()
        pcall(RequestCollisionAtCoord, dest)
        pcall(FreezeEntityPosition, ent, true)
        pcall(SetEntityCoordsNoOffset, ent, dest, false, false, false, -1.0)
        Wait(250)
        pcall(RequestCollisionAtCoord, dest)
        pcall(FreezeEntityPosition, ent, false)
        print(('[tp-amigo] Teleportado ate %s (%.1f, %.1f, %.1f)'):format(tostring(name), x, y, z))
    end)
end)

RegisterNetEvent('tpamigo:positions', function(list)
    if type(list) ~= 'table' then return end
    local myId = GetPlayerServerId(PlayerId())
    local seen = {}
    local rows = {}

    for _, p in ipairs(list) do
        if p.id and p.id ~= myId then
            seen[p.id] = true
            local coords = vector3(p.x, p.y, p.z)
            local blip = blips[p.id]
            local exists = false
            if blip and blip ~= 0 then
                local okEx, resEx = pcall(DoesBlipExist, blip)
                exists = (okEx and resEx) and true or false
            end

            if exists then
                pcall(SetBlipCoords, blip, coords)
            else
                local okAdd, newBlip = pcall(BlipAddForCoords, 1664425300, coords)
                if not okAdd or not newBlip or newBlip == 0 then
                    okAdd, newBlip = pcall(BlipAddForCoords, -1282792512, coords)
                end
                if okAdd and newBlip and newBlip ~= 0 then
                    blips[p.id] = newBlip
                end
            end

            local pIdx = GetPlayerFromServerId(p.id)
            local rPed = (pIdx and pIdx ~= -1) and GetPlayerPed(pIdx) or 0
            local inVeh = 0
            local rVeh = 0
            if rPed and rPed ~= 0 then
                local okIV, resIV = pcall(IsPedInAnyVehicle, rPed, false, false, false)
                if okIV and resIV then
                    inVeh = 1
                    local okV, resV = pcall(GetVehiclePedIsUsing, rPed, false)
                    if okV and resV then
                        rVeh = resV
                    end
                end
            end

            rows[#rows + 1] = ('%d,%s,%d,%d,%.3f,%.3f,%.3f,%d'):format(
                p.id, sanitizeName(p.name), tonumber(rPed) or 0, tonumber(rVeh) or 0, p.x, p.y, p.z, inVeh
            )
        end
    end

    SetResourceKvp('my_id', tostring(myId))
    SetResourceKvp('players_v1', 'VIMP_BEGIN|' .. table.concat(rows, ';') .. '|VIMP_END')

    for id, b in pairs(blips) do
        if not seen[id] then
            if ClearBlip then
                pcall(ClearBlip, b)
            elseif RemoveBlip then
                pcall(RemoveBlip, b)
            end
            blips[id] = nil
        end
    end
end)

-- Physics, anti-crash seat shield & audio smoothing loop:
-- 1. Anti-floating remote vehicles (skipping local player's shared car)
-- 2. Anti-jumping remote peds while sprinting
-- 3. Anti-crash seat -1 shield when sharing a remote-owned vehicle
-- 4. Smooth engine/wheel speed when riding as passenger at high speed
CreateThread(function()
    while true do
        Wait(0)
        simMs = simMs + 16
        local now = nowMs()
        local myP = PlayerId()
        local me = PlayerPedId()

        local okMeVeh, meInVeh = pcall(IsPedInAnyVehicle, me, false, false, false)
        local myVeh = 0
        local myDriver = 0
        if okMeVeh and meInVeh then
            local okMV, mv = pcall(GetVehiclePedIsUsing, me, false)
            if okMV and mv and mv ~= 0 then
                myVeh = mv
                local okMD, md = pcall(GetPedInVehicleSeat, myVeh, -1)
                if okMD and md then
                    myDriver = md
                end
            end
        else
            meInVeh = false
        end

        for _, p in ipairs(GetActivePlayers()) do
            if p ~= myP then
                local rPed = GetPlayerPed(p)
                if rPed and rPed ~= 0 then
                    local okIV, inVeh = pcall(IsPedInAnyVehicle, rPed, false, false, false)
                    if okIV and inVeh then
                        local okVeh, rVeh = pcall(GetVehiclePedIsUsing, rPed, false)
                        if okVeh and rVeh and rVeh ~= 0 then
                            local okRD, rDrv = pcall(GetPedInVehicleSeat, rVeh, -1)
                            if okRD and rDrv == rPed then
                                remoteOwnedVehs[rVeh] = { owner = rPed, seen = now }
                            end

                            if rVeh ~= myVeh then
                                pcall(SetVehicleGravity, rVeh, true)
                                pcall(SetEntityHasGravity, rVeh, true)
                                local okW, onWheels = pcall(IsVehicleOnAllWheels, rVeh)
                                local okH, h = pcall(GetEntityHeightAboveGround, rVeh, true)
                                local okS, spd = pcall(GetEntitySpeed, rVeh)
                                if okW and not onWheels and okH and h and h > 0.32 and h < 2.2 then
                                    local s = (okS and spd) and spd or 0.0
                                    if s < 3.5 then
                                        if (now - (lastGroundFixMs[rVeh] or 0)) > 250 then
                                            pcall(SetVehicleOnGroundProperly, rVeh, false, 0, false)
                                            lastGroundFixMs[rVeh] = now
                                        end
                                    else
                                        if GetEntitySpeedVector then
                                            local okSV, vel = pcall(GetEntitySpeedVector, rVeh, false)
                                            if okSV and vel then
                                                local vz = -math.min(h * 4.0, 5.5)
                                                pcall(SetEntityVelocity, rVeh, vector3(vel.x, vel.y, vz))
                                            elseif h > 0.65 and (now - (lastGroundFixMs[rVeh] or 0)) > 350 then
                                                pcall(SetVehicleOnGroundProperly, rVeh, false, 0, false)
                                                lastGroundFixMs[rVeh] = now
                                            end
                                        elseif h > 0.65 and (now - (lastGroundFixMs[rVeh] or 0)) > 350 then
                                            pcall(SetVehicleOnGroundProperly, rVeh, false, 0, false)
                                            lastGroundFixMs[rVeh] = now
                                        end
                                    end
                                end
                            end
                        end
                    else
                        if not configuredPeds[rPed] then
                            configuredPeds[rPed] = true
                            if SetCanAutoVaultOnEntity then pcall(SetCanAutoVaultOnEntity, rPed, false) end
                            if SetPedCanRagdoll then pcall(SetPedCanRagdoll, rPed, false) end
                        end
                        local okJ, jumping = pcall(IsPedJumping, rPed)
                        local okV, vaulting = IsPedVaulting and pcall(IsPedVaulting, rPed) or false, false
                        if (okJ and jumping) or (okV and vaulting) then
                            local okH, h = pcall(GetEntityHeightAboveGround, rPed, true)
                            if okH and h and h < 1.3 then
                                local prev = lastJumpMs[rPed] or 0
                                if prev > 0 and (now - prev) < 1400 then
                                    pcall(ClearPedTasks, rPed, true, false)
                                end
                                lastJumpMs[rPed] = now
                            end
                        end
                    end
                end
            end
        end

        -- Expire stale remoteOwnedVehs entries older than 45 s when local player isn't in them
        if (now - lastSweepMs) > 5000 then
            lastSweepMs = now
            for veh, info in pairs(remoteOwnedVehs) do
                if veh ~= myVeh and (now - info.seen) > 45000 then
                    remoteOwnedVehs[veh] = nil
                end
            end
        end

        -- Local player seat -1 anti-crash shield in remote-owned vehicles
        local inRemoteOwned = meInVeh and myVeh ~= 0 and remoteOwnedVehs[myVeh] ~= nil
        if inRemoteOwned then
            remoteOwnedVehs[myVeh].seen = now
            if SetPedConfigFlag then
                pcall(SetPedConfigFlag, me, 184, true)
                preventShuffleActive = true
            end
            if myDriver == me and (now - lastSeatYieldMs) > 600 then
                lastSeatYieldMs = now
                local moved = false
                if IsVehicleSeatFree and SetPedIntoVehicle then
                    for _, s in ipairs({ 0, 1, 2 }) do
                        local okF, free = pcall(IsVehicleSeatFree, myVeh, s)
                        if okF and free then
                            pcall(SetPedIntoVehicle, me, myVeh, s)
                            moved = true
                            break
                        end
                    end
                end
                if not moved and TaskLeaveAnyVehicle then
                    pcall(TaskLeaveAnyVehicle, me, 0, 16)
                end
                print('[tp-amigo] Anti-crash: assento do motorista (-1) liberado em veiculo remoto')
            end
        elseif preventShuffleActive then
            if SetPedConfigFlag then
                pcall(SetPedConfigFlag, me, 184, false)
            end
            preventShuffleActive = false
        end

        -- Passenger high-speed engine/tire audio stabilization (only when a valid remote driver is seated)
        if meInVeh and myVeh ~= 0 and myDriver ~= 0 and myDriver ~= me then
            local okPos, curPos = pcall(GetEntityCoords, myVeh, true)
            if okPos and curPos then
                if passVeh ~= myVeh or not passLastPos then
                    passVeh = myVeh
                    passLastPos = curPos
                    passLastMs = now
                    passSmoothSpeed = 0.0
                else
                    local dtMs = now - passLastMs
                    if dtMs >= 1 then
                        local dt = clamp(dtMs / 1000.0, 0.004, 0.25)
                        local dx = curPos.x - passLastPos.x
                        local dy = curPos.y - passLastPos.y
                        local dz = curPos.z - passLastPos.z
                        local dist = math.sqrt(dx * dx + dy * dy + dz * dz)
                        local instSpeed = dist / dt
                        if instSpeed > 95.0 then
                            instSpeed = passSmoothSpeed
                        end
                        local target = math.min(instSpeed, 58.0)
                        local maxStep = 14.0 * dt
                        passSmoothSpeed = passSmoothSpeed + clamp((target - passSmoothSpeed) * 0.18, -maxStep, maxStep)

                        pcall(SetVehicleEngineOn, myVeh, true, true, false)
                        if passSmoothSpeed > 1.2 then
                            pcall(SetVehicleForwardSpeed, myVeh, passSmoothSpeed, false)
                        end
                    end
                    passLastPos = curPos
                    passLastMs = now
                end
            end
        else
            passVeh = 0
            passLastPos = nil
            passSmoothSpeed = 0.0
        end
    end
end)