fx_version 'cerulean'
game 'common'
version '1.1.0'
lua54 'yes'
description 'Every other player on the minimap and the map, for every player'

-- While this resource runs, every player's client puts the game's own blip on the other players in range
-- (vimp_range), or on all of them with Config.Global in config.lua. Stop it and the blips go.
shared_script 'config.lua'
server_script 'server.lua'
