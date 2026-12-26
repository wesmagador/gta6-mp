-- pvp: the players' commands for the server's PvP rule (server.cfg: set vimp_pvp "on" | "opt-in" | "teams" | "off").
--   /passive [on|off|status]   nobody hurts you and you hurt nobody
--   /pvp [status]              back to PvP (after a countdown)
--   /team N                    with vimp_pvp "teams": team 1..8, 0 for none
-- The server keeps the state and the cooldowns, and answers in the chat (VimpPvpCommand).

for _, name in ipairs({ 'passive', 'pvp', 'team' }) do
  RegisterCommand(name, function(source, args)
    if source == 0 then return end   -- the console has no PvP state
    VimpPvpCommand(source, ('/%s %s'):format(name, table.concat(args, ' ')))
  end, false)
end
