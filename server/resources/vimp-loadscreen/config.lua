-- vimp-loadscreen: what the server's players see while they join. `restart vimp-loadscreen` in the server window
-- sends a change to the players who join after it.
Config = {}

-- The big title. nil: the server's name (sv_hostname in server.cfg).
Config.Title = nil

-- The line under it. nil: what the server says of itself (sets sv_projectDesc in server.cfg).
Config.Tagline = nil

-- A picture of your own behind everything, a file in html/ (name it in fxmanifest.lua's files too), for example
-- 'background.jpg'. nil: VI:MP's Vice City sunset.
Config.Background = nil

-- Your logo at the top left, a file in html/ (name it in fxmanifest.lua's files too). nil: the VI:MP wordmark.
Config.Logo = nil

-- The accent colour (the bars and the step being done), as CSS.
Config.Accent = '#ff4f8b'

-- Shown one after the other at the bottom left. {}: none.
Config.Tips = {
	'Enter abre o chat com todo mundo do servidor.',
	'F3 mostra quem esta jogando e a que distancia.',
	'Segure N para falar com quem esta perto.',
	'Home abre o menu para teleportar ate um amigo.',
}

-- How long each tip stays (seconds).
Config.TipSeconds = 8

-- Where to find you, at the bottom right. {}: none.
Config.Links = {
	-- { label = 'Discord', text = 'discord.gg/yourserver' },
	-- { label = 'Web', text = 'yourserver.com' },
}

-- Once the player is in, it stays at least this long after the server's resources began to start (seconds).
Config.MinSeconds = 2

-- false: it closes by itself once every resource has started and the player is in the world.
-- true: it stays until a script of yours closes it (after a login or a character menu is ready):
--   TriggerEvent('vimp-loadscreen:shutdown')   or   exports['vimp-loadscreen']:Shutdown()
Config.ManualShutdown = false

-- It closes after this long whatever happens (seconds): a script that failed must not keep players behind it.
Config.MaxSeconds = 120
