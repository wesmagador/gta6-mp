fx_version 'cerulean'
game 'common'
version '1.0.2'
lua54 'yes'
description "The players' PvP commands: /passive, /pvp and /team"

-- The rule itself is server.cfg's vimp_pvp; without this resource it stays as the server set it and the players
-- have no commands.
server_script 'server.lua'
