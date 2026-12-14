local lastTargetIdx = {}
local serverHour = 12
local serverMin = 0
local serverSec = 0

local function getOtherValidPlayers(srcNum)
    local targets = {}
    for _, pid in ipairs(GetPlayers()) do
        local num = tonumber(pid)
        if num and num ~= srcNum then
            local ped = GetPlayerPed(pid)
            if ped ~= 0 and DoesEntityExist(ped) then
                local pos = GetEntityCoords(ped)
                if pos and (pos.x ~= 0.0 or pos.y ~= 0.0 or pos.z ~= 0.0) then
                    targets[#targets + 1] = {
                        id = num,
                        name = GetPlayerName(pid) or ('Player ' .. tostring(num)),
                        pos = pos,
                    }
                end
            end
        end
    end
    table.sort(targets, function(a, b) return a.id < b.id end)
    return targets
end

local function broadcastClock()
    TriggerClientEvent('tpamigo:clock', -1, serverHour, serverMin, serverSec)
end

RegisterNetEvent('tpamigo:syncme', function()
    local src = tonumber(source)
    if not src then return end
    TriggerClientEvent('tpamigo:clock', src, serverHour, serverMin, serverSec)
end)

RegisterNetEvent('tpamigo:sethour', function(h)
    local hr = math.floor(tonumber(h) or -1)
    if hr >= 0 and hr <= 23 then
        serverHour = hr
        serverMin = 0
        serverSec = 0
        print(('[tp-amigo] Hora global alterada para %02d:00 por player %s'):format(serverHour, tostring(source)))
        broadcastClock()
    end
end)

RegisterCommand('hora', function(src, args)
    local hr = math.floor(tonumber(args and args[1]) or -1)
    if hr >= 0 and hr <= 23 then
        serverHour = hr
        serverMin = 0
        serverSec = 0
        print(('[tp-amigo] Hora global alterada via /hora para %02d:00'):format(serverHour))
        broadcastClock()
    end
end, false)

RegisterNetEvent('tpamigo:request', function(targetId)
    local src = tonumber(source)
    if not src then return end

    local targets = getOtherValidPlayers(src)
    if #targets == 0 then
        TriggerClientEvent('tpamigo:result', src, false, 'Nenhum outro jogador online no momento', 0.0, 0.0, 0.0)
        return
    end

    local target = nil
    local reqId = tonumber(targetId)
    if reqId then
        for _, t in ipairs(targets) do
            if t.id == reqId then
                target = t
                break
            end
        end
    end

    if not target then
        local nextIdx = ((lastTargetIdx[src] or 0) % #targets) + 1
        lastTargetIdx[src] = nextIdx
        target = targets[nextIdx]
    end

    print(('[tp-amigo] %s -> %s (%.1f, %.1f, %.1f)'):format(
        GetPlayerName(src) or tostring(src),
        target.name,
        target.pos.x,
        target.pos.y,
        target.pos.z
    ))
    TriggerClientEvent('tpamigo:result', src, true, target.name, target.pos.x, target.pos.y, target.pos.z)
end)

AddEventHandler('playerDropped', function()
    local src = tonumber(source)
    if src then
        lastTargetIdx[src] = nil
    end
end)

-- Advance synchronized game clock (1 in-game minute every 2000 ms)
CreateThread(function()
    while true do
        Wait(2000)
        serverMin = serverMin + 1
        if serverMin >= 60 then
            serverMin = 0
            serverHour = (serverHour + 1) % 24
        end
        broadcastClock()
    end
end)

-- Broadcast live player positions every 500 ms
CreateThread(function()
    while true do
        Wait(500)
        local list = {}
        for _, pid in ipairs(GetPlayers()) do
            local num = tonumber(pid)
            if num then
                local ped = GetPlayerPed(pid)
                if ped ~= 0 and DoesEntityExist(ped) then
                    local pos = GetEntityCoords(ped)
                    if pos and (pos.x ~= 0.0 or pos.y ~= 0.0 or pos.z ~= 0.0) then
                        list[#list + 1] = {
                            id = num,
                            name = GetPlayerName(pid) or ('Player ' .. tostring(num)),
                            x = pos.x,
                            y = pos.y,
                            z = pos.z,
                        }
                    end
                end
            end
        end
        TriggerClientEvent('tpamigo:positions', -1, list)
    end
end)