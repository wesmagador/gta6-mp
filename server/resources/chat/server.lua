-- chat: who joins, who leaves and who dies, as lines in everyone's chat. The chat window itself is the client's.
-- Change the lines here, or take a handler out to have none.

local function say(line)
  TriggerClientEvent('chat:addMessage', -1, line)
end

AddEventHandler('playerJoining', function()
  say(('%s joined'):format(GetPlayerName(source) or '?'))
end)

AddEventHandler('playerDropped', function(reason)
  if reason == 'reconnecting' then return end   -- the same player is back in at once
  say(('%s %s'):format(GetPlayerName(source) or '?', reason == 'timed out' and 'lost connection' or 'left'))
end)

-- playerDied: the player, the player the kill is credited to (0: nobody) and the weapon's hash (0: a vehicle).
AddEventHandler('playerDied', function(id, killer, weapon)
  local victim = GetPlayerName(id) or '?'
  local by = killer and killer ~= 0 and GetPlayerName(killer) or nil
  if not by then
    say(('%s died'):format(victim))
  elseif weapon == 0 then
    say(('%s ran over %s'):format(by, victim))
  else
    say(('%s killed %s'):format(by, victim))
  end
end)
