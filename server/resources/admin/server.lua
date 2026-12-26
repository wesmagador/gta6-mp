-- admin: /players, /tp <id|name>, /bring <id|name> and /announce <text>, typed in the chat or (without the
-- slash) in the server window. Each is restricted: a player needs ACE command.<name>, as with kick and ban.
-- /players and /announce work from the server window too; /tp and /bring need a player to move.
--
-- The set of commands was suggested by VI-MP's admin menu (elaaabozak, plugin/vimp_admin.inc); no code from it.

local function reply(src, text)
    if src == 0 then
        print(text)
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'admin', text } })
    end
end

-- Where a player is, as the server last heard; nil before it has.
local function where(id)
    if not DoesEntityExist(id) then return nil end
    return GetEntityCoords(GetPlayerPed(id))
end

-- A player by id, by name, or by the start of a name that only one has.
local function find(text, require_unique)
    local id = tonumber(text)
    if id then
        id = math.tointeger(id)
        if id and GetPlayerName(id) then return id end
        return nil, ('no player %s'):format(text)
    end
    local wanted, matches, exact = text:lower(), {}, {}
    for _, p in ipairs(GetPlayers()) do
        local name = GetPlayerName(p):lower()
        if name == wanted then
            if not require_unique then return tonumber(p) end
            exact[#exact + 1] = tonumber(p)
        end
        if name:sub(1, #wanted) == wanted then matches[#matches + 1] = tonumber(p) end
    end
    if #exact == 1 then return exact[1] end
    if #exact > 1 then return nil, ('more than one player is named %s; use an id'):format(text) end
    if #matches == 1 then return matches[1] end
    return nil, #matches == 0 and ('no player %s'):format(text) or ('more than one player starts with %s'):format(text)
end

RegisterCommand('players', function(src)
    local me = src ~= 0 and where(src)
    local ids = GetPlayers()
    reply(src, ('%d player(s)'):format(#ids))
    for _, p in ipairs(ids) do
        local id = tonumber(p)
        local line = ('#%d %s'):format(id, GetPlayerName(id))
        local at = where(id)
        if src == 0 then
            -- The server window also shows the license, to give a player rights with add_principal.
            line = ('%s, %s'):format(line, GetPlayerIdentifierByType(id, 'license') or 'no license')
        elseif id == src then
            line = line .. ' (you)'
        elseif me and at then
            line = ('%s, %.0f m'):format(line, #(at - me))
        end
        reply(src, line)
    end
end, true)

-- Moves player `who` beside player `to`; true if both are somewhere known.
local function move(src, who, to)
    local at = where(to)
    if not at or not where(who) then
        reply(src, 'the server does not know where that player is yet')
        return false
    end
    TriggerClientEvent('admin:teleport', who, at.x, at.y, at.z)
    return true
end

-- The other player a command names; nil (and told why) when there is none.
local function other(src, args, usage)
    if src == 0 then
        print('only a player can do that: type it in the game')
        return nil
    end
    if #args == 0 then
        reply(src, usage)
        return nil
    end
    local id, why = find(table.concat(args, ' '))
    if not id then
        reply(src, why)
    elseif id == src then
        reply(src, 'that is you')
        return nil
    end
    return id
end

RegisterCommand('tp', function(src, args)
    local id = other(src, args, 'usage: /tp <id|name>')
    if id and move(src, src, id) then
        reply(src, ('to %s'):format(GetPlayerName(id)))
        print(('%s teleported to %s'):format(GetPlayerName(src), GetPlayerName(id)))
    end
end, true)

RegisterCommand('bring', function(src, args)
    local id = other(src, args, 'usage: /bring <id|name>')
    if id and move(src, id, src) then
        reply(src, ('brought %s'):format(GetPlayerName(id)))
        reply(id, ('%s brought you to them'):format(GetPlayerName(src)))
        print(('%s brought %s'):format(GetPlayerName(src), GetPlayerName(id)))
    end
end, true)

local function chat_moderation(src, args, muted)
    if #args == 0 then return reply(src, muted and 'usage: /mute <id|name>' or 'usage: /unmute <id|name>') end
    local id, why = find(table.concat(args, ' '), true)
    if not id then return reply(src, why) end
    local ok, err = VimpModeratePlayerChat(src, id, muted)
    if not ok then return reply(src, err) end
end

local occupied = {}
for _, command in ipairs(GetRegisteredCommands()) do
    if command.name == 'mute' or command.name == 'unmute' then
        occupied[#occupied + 1] = ('/%s (%s)'):format(command.name, command.resource)
    end
end
if #occupied > 0 then
    print(('chat moderation commands not registered: already in use: %s'):format(table.concat(occupied, ', ')))
else
    RegisterCommand('mute', function(src, args)
        chat_moderation(src, args, true)
    end, true)

    RegisterCommand('unmute', function(src, args)
        chat_moderation(src, args, false)
    end, true)
end

RegisterCommand('announce', function(src, args)
    local text = table.concat(args, ' ')
    if text == '' then return reply(src, 'usage: /announce <text>') end
    TriggerClientEvent('chat:addMessage', -1, { args = { 'ANNOUNCEMENT', text } })
    print(('announce by %s: %s'):format(src == 0 and 'the server' or GetPlayerName(src), text))
end, true)
