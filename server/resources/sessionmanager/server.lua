-- sessionmanager: VI:MP's server hosts the session itself. This one keeps a list scripts can read
-- (exports.sessionmanager:getSession(), GlobalState.sessionPlayers) and answers FiveM's old hostingSession events,
-- so that a resource that sends them does not wait for ever. `session` in the server window lists it.
--
-- Taken from vimp (gecko-vimp), https://github.com/Geckomacabre/vimp, commit c4a47fe,
-- resources/[system]/sessionmanager/server.lua. Copyright (c) the vimp contributors, GPL-3.0-or-later.
-- Changed for VI:MP: the list is also filled with who is already in when the resource (re)starts, and the export
-- gives a copy.

local session = {}   -- server id -> { name, since }

local function publish()
    local n = 0
    for _ in pairs(session) do n = n + 1 end
    GlobalState.sessionPlayers = n
end

local function add(id)
    session[id] = { name = GetPlayerName(id), since = GetGameTimer() }
    publish()
end

for _, id in ipairs(GetPlayers()) do session[tonumber(id)] = { name = GetPlayerName(id), since = GetGameTimer() } end
publish()

AddEventHandler('playerJoining', function()
    add(source)
end)

AddEventHandler('playerDropped', function()
    session[source] = nil
    publish()
end)

RegisterNetEvent('hostingSession', function()
    TriggerClientEvent('sessionHostResult', source, 'free')
end)
RegisterNetEvent('hostedSession', function() end)

-- Keep lobby membership separate from interest/visibility and match participation.
-- Bucket assignments may change during a session, so ask the server at read time.
local function snapshot(bucket)
    local copy = {}
    for id, p in pairs(session) do
        if bucket == nil or GetPlayerRoutingBucket(id) == bucket then
            copy[id] = { name = p.name, since = p.since }
        end
    end
    return copy
end

exports('getSession', function() return snapshot(nil) end)

exports('getSessionInBucket', function(bucket)
    -- Never treat a missing/malformed bucket as bucket 0 or as the whole server.
    if type(bucket) ~= 'number' then return {} end
    local value = math.tointeger(bucket)
    if not value or value < -2147483648 or value > 2147483647 then return {} end
    return snapshot(value)
end)

RegisterCommand('session', function(src)
    if src ~= 0 then return end
    for id, p in pairs(session) do
        print(('[%d] %s, %d s'):format(id, p.name or '?', (GetGameTimer() - p.since) // 1000))
    end
end, true)
