fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vimp-loadscreen'
description "The server's loading screen, in VI:MP's design: its name, what it says of itself, how far the join is, tips and links"
version '1.0.0'

shared_script 'config.lua'
client_script 'client.lua'
server_script 'server.lua'

-- The server's loading screen (FiveM's `loadscreen`): VI:MP shows it from the first moment of the join, before the
-- player is let in, and client.lua closes it once the player is in (loadscreen_manual_shutdown).
loadscreen 'html/index.html'
loadscreen_manual_shutdown 'yes'
files {
	'html/index.html',
	'html/style.css',
	'html/app.js',
	'html/fonts/*.ttf',
	-- A picture of your own (Config.Background, Config.Logo): put it in html/ and name it here too.
	-- 'html/background.jpg',
}
