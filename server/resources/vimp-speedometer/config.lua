-- vimp-speedometer: what the server's players get. `restart vimp-speedometer` in the server window sends a change.
Config = {}

-- 'kmh' or 'mph'.
Config.Units = 'kmh'

-- Where it sits: 'bottom-right' (default), 'bottom-left', 'bottom-center'. Offsets in pixels of a 1080p screen
-- (bottom-left sits above VI:MP's badge and chat by default).
Config.Position = 'bottom-right'
Config.OffsetX = 40
Config.OffsetY = 40

-- Size: 1 is about 300 px on a 1080p screen.
Config.Scale = 1.0

-- Also for passengers (false: only whoever drives).
Config.Passengers = false

-- How often the game tells the page (ms); the page glides between them.
Config.UpdateMs = 60

-- The accent colour (the arc and the shift light), as CSS.
Config.Accent = '#ff4f8b'
