-- basic-gamemode: the server's say on where every player starts and with which body. Change it here; a server that
-- wants its own rules (a framework, a character menu) stops this resource and calls spawnmanager itself.
Config = {}

-- Where players start and come back after dying: { x = , y = , z = , heading = }, or nil to leave them where
-- server.cfg's vimp_spawn (or, without it, the game) put them. Set one or the other, not both: with both, the
-- player is seen going to one and back to the other as they join.
Config.spawn = nil
-- Example, the beach in Vice City that the launcher's Host server uses:
-- Config.spawn = { x = -2283.9, y = -5936.5, z = 2.9, heading = 0.0 }

-- The body every player gets: a model's 64-bit key as "0x" + 16 hex digits, or nil to keep the game's own
-- character. GTA VI's models are not joaat names, so a name does not work here.
Config.model = nil
-- Example: Lucia.
-- Config.model = '0x6B13B6B43F959856'

-- Put the player back at Config.spawn (and in Config.model) after dying, without the game's wait and its hospital. How
-- long after is spawnmanager's Config.RespawnDelay.
Config.respawn = true

-- The doors of the hospitals. The game brings a dead player back at a hospital, but for some of them on the roof:
-- a player who comes back within 150 m of one of these is put at its door instead. { x = , y = , z = , heading = },
-- the place where a player stands (not the ground below, and no ground is looked for); without a heading the
-- player keeps the one the game gave. Not used when Config.spawn and Config.respawn send the player elsewhere.
Config.hospitals = {
    { x = -1176.7, y = 1062.4, z = 6.5 },
}
