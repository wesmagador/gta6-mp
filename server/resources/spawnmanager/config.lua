-- spawnmanager: used only while a script turned auto-spawn on (setAutoSpawn), as basic-gamemode does with Config.spawn.
Config = {}

-- How long a player lies dead before they are brought back at their spawn point (milliseconds). One who still
-- moves then (a falling body, not one in a car) is brought back once at rest. The game's own hospital comes about 6 s after
-- the death: with a longer delay than that the player sees it first, and is taken to the spawn point then.
Config.RespawnDelay = 2000
