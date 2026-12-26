-- tp-amigo: teleporte ate outro jogador, para todos, e /hora, so para admins.
-- Relogio, blips, nomes, chat e voz sao do proprio VI:MP 0.3.9 e dos resources padrao.

local COOLDOWN_MS = 3000
local lastTeleport = {}

local function tell(src, text)
    if src == 0 then
        print(text)
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'teleporte', text } })
    end
end

-- Onde o jogador esta, pelo que o servidor sabe; nil se ainda nao sabe.
local function where(id)
    local ped = GetPlayerPed(id)
    if not ped or ped == 0 or not DoesEntityExist(ped) then return nil end
    local pos = GetEntityCoords(ped)
    if not pos or (pos.x == 0.0 and pos.y == 0.0 and pos.z == 0.0) then return nil end
    return pos
end

local function others(src)
    local me, list = where(src), {}
    for _, p in ipairs(GetPlayers()) do
        local id = tonumber(p)
        if id ~= src then
            local pos = where(id)
            if pos then
                list[#list + 1] = {
                    id = id,
                    name = GetPlayerName(id) or ('Jogador ' .. id),
                    dist = me and #(pos - me) or -1,
                }
            end
        end
    end
    table.sort(list, function(a, b) return a.id < b.id end)
    return list
end

local function teleport(src, target)
    target = math.tointeger(tonumber(target))
    if not target or target == src or not GetPlayerName(target) then
        return tell(src, 'esse jogador nao esta no servidor')
    end
    local now = GetGameTimer()
    if lastTeleport[src] and now - lastTeleport[src] < COOLDOWN_MS then
        return tell(src, 'espere um pouco antes de teleportar de novo')
    end
    local pos = where(target)
    if not pos then return tell(src, 'o servidor ainda nao sabe onde esse jogador esta') end
    lastTeleport[src] = now
    TriggerClientEvent('tpamigo:go', src, GetPlayerName(target), pos.x, pos.y, pos.z)
    print(('%s -> %s (%.1f, %.1f, %.1f)'):format(GetPlayerName(src), GetPlayerName(target), pos.x, pos.y, pos.z))
end

RegisterNetEvent('tpamigo:list', function()
    local src = tonumber(source)
    TriggerClientEvent('tpamigo:players', src, others(src))
end)

RegisterNetEvent('tpamigo:request', function(target)
    teleport(tonumber(source), target)
end)

-- /tpamigo abre o menu; /tpamigo <id> vai direto.
RegisterCommand('tpamigo', function(src, args)
    if src == 0 then return print('so um jogador pode usar: digite no chat do jogo') end
    if args[1] then
        teleport(src, args[1])
    else
        TriggerClientEvent('tpamigo:open', src)
    end
end, false)

-- /hora <0-23>: restrito (ACE command.hora), porque muda o relogio de todos.
RegisterCommand('hora', function(src, args)
    local hour = math.tointeger(tonumber(args[1]))
    if not hour or hour < 0 or hour > 23 then return tell(src, 'uso: /hora <0-23>') end
    SetConvar('vimp_time', ('%02d:00'):format(hour))
    tell(src, ('relogio de todos em %02d:00'):format(hour))
end, true)

AddEventHandler('playerDropped', function()
    lastTeleport[tonumber(source) or 0] = nil
end)
