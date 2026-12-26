-- playerblips: what the server's players see on the map. `restart playerblips` in the server window applies a change.
Config = {}

-- false: each player sees the others only while they are in range (the server's vimp_range, 300 m by default).
-- true: every player sees every other player on the map, wherever they are (it shows everyone where everyone is).
Config.Global = true
