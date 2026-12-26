-- hardcap: no more players than sv_maxclients.
--
-- Taken from vimp (gecko-vimp), https://github.com/Geckomacabre/vimp, commit c4a47fe,
-- resources/[system]/hardcap/server.lua. Copyright (c) the vimp contributors, GPL-3.0-or-later.
-- Changed for VI:MP: the players are counted with GetPlayers (so a restart of the resource does not lose the
-- count), the refusal goes through deferrals, and nothing is refused while sv_maxclients is not set.
--
-- The server itself refuses a player over its limit (--max or sv_maxclients at start). This resource also holds
-- a cap lowered while it runs: `set sv_maxclients 8` from a script. GetPlayers does not list the players still
-- connecting, so those are counted here from the moment they are let through.

local letThrough = {}   -- temporary id -> true, until they join or give up

AddEventHandler('playerConnecting', function(name, setKickReason, deferrals)
    local src = source
    local cap = GetConvarInt('sv_maxclients', 0)
    if cap <= 0 then return end
    local count = #GetPlayers()
    for id in pairs(letThrough) do
        if GetPlayerName(id) then count = count + 1 else letThrough[id] = nil end
    end
    if count >= cap then
        print(('hardcap: %s refused, %d/%d players'):format(tostring(name), count, cap))
        setKickReason(('This server is full (%d players).'):format(cap))
        CancelEvent()
    else
        letThrough[src] = true
    end
end)

AddEventHandler('playerJoining', function(temporaryId)
    letThrough[tonumber(temporaryId) or 0] = nil
end)
