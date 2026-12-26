fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vimp-speedometer'
description 'A sports-car speedometer for the driver: speed, a rev counter and gear worked out from the speed, engine and body'
version '1.0.5'

shared_script 'config.lua'
client_script 'client.lua'

ui_page 'html/index.html'
files {
	'html/index.html',
	'html/style.css',
	'html/app.js',
	'html/fonts/*.ttf',
}
