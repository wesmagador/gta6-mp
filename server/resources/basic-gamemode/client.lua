-- basic-gamemode: hands config.lua to spawnmanager once the world is up, and turns its auto-respawn on.
-- With Config.spawn and Config.model both nil that part does nothing: players stay where VI:MP put them.
-- It also puts a player the game brought back on a hospital's roof at that hospital's door (Config.hospitals).

local function worldUp()
    local ped = PlayerPedId()
    return ped ~= 0 and not GetIsLoadingScreenActive() and IsScreenFadedIn()
end

local SETTLED = 4000  -- ms after the world is up when VI:MP's own start is done (3 s, and a second to act)
local AWAY = 30.0     -- m from Config.spawn: further than a player walks meanwhile

CreateThread(function()
    if not Config.spawn and not Config.model then return end
    local point = nil
    if Config.spawn then
        point = {
            x = Config.spawn.x, y = Config.spawn.y, z = Config.spawn.z,
            heading = Config.spawn.heading or 0.0, model = Config.model,
        }
    else
        point = { model = Config.model }  -- spawnmanager keeps the player where they are and changes the body
    end
    -- Only the place: at once, while the game settles. The body needs a settled world (below).
    local since = nil
    while true do
        if worldUp() then
            since = since or GetGameTimer()
            if GetGameTimer() - since >= 500 then break end
        else
            since = nil
        end
        Wait(100)
    end
    local function place()
        local ped = PlayerPedId()
        RequestCollisionAtCoord(point.x + 0.0, point.y + 0.0, point.z + 0.0)
        SetEntityCoords(ped, point.x + 0.0, point.y + 0.0, point.z + 0.0)
        SetEntityHeading(ped, point.heading)
    end
    local function away()
        local c = GetEntityCoords(PlayerPedId())
        return math.sqrt((c.x - point.x) ^ 2 + (c.y - point.y) ^ 2) > AWAY
    end
    if Config.spawn then place() end
    -- VI:MP ends the story's prologue 3 s after the world is up, and moves the player to vimp_spawn if server.cfg has
    -- one. The player is put back at Config.spawn if that, or the prologue, took them away.
    while GetGameTimer() - since < SETTLED do
        Wait(100)
        if not worldUp() then
            since = GetGameTimer()  -- a fade: the 3 s start again
        elseif Config.spawn and away() then
            place()
        end
    end
    -- Already there: only the body and playerSpawned, so a player who took a few steps is not pulled back.
    local first = Config.spawn and away() and point or { model = Config.model }
    if Config.spawn and Config.respawn then
        exports.spawnmanager:setAutoSpawnCallback(function()
            local to = first or point
            first = nil
            exports.spawnmanager:spawnPlayer(to)
        end)
        exports.spawnmanager:setAutoSpawn(true)  -- spawns now, and again after each death
        return
    end
    exports.spawnmanager:spawnPlayer(first)
    if not Config.respawn or not Config.model then return end
    -- Only a body: the game brings the player back where it wants, and they get the body again.
    local died = false
    while true do
        Wait(250)
        local ped = PlayerPedId()
        if ped ~= 0 and IsEntityDead(ped) then
            died = true
        elseif ped ~= 0 and died then
            died = false
            exports.spawnmanager:spawnPlayer(point)
        end
    end
end)

-- How near a hospital's door (m, on the map) the game must have brought the player back for the door to be theirs,
-- and how near the door (m) they are already there.
local HOSPITAL_RANGE = 150.0
local AT_DOOR = 3.0

local function hospitalDoor(pos)
    local best, bestD = nil, HOSPITAL_RANGE
    for _, h in ipairs(Config.hospitals) do
        local dx, dy = pos.x - h.x, pos.y - h.y
        local d = math.sqrt(dx * dx + dy * dy)
        if d <= bestD then best, bestD = h, d end
    end
    return best
end

-- After a death the game brings the player back at a hospital by itself. For the next seconds of that new life the
-- player is watched, and one who is at a hospital but not at its door (the roof) is put at the door, once.
CreateThread(function()
    if type(Config.hospitals) ~= 'table' or #Config.hospitals == 0 then return end
    if Config.spawn and Config.respawn then return end  -- spawnmanager takes the player to Config.spawn
    local died, aliveSince = false, nil
    while true do
        Wait(100)
        local ped = PlayerPedId()
        if ped ~= 0 and IsEntityDead(ped) then
            died, aliveSince = true, nil
        elseif ped ~= 0 and died then
            aliveSince = aliveSince or GetGameTimer()
            local pos = GetEntityCoords(ped)
            local door = hospitalDoor(pos)
            if door then
                local dx, dy, dz = pos.x - door.x, pos.y - door.y, pos.z - door.z
                if math.sqrt(dx * dx + dy * dy + dz * dz) > AT_DOOR then
                    RequestCollisionAtCoord(door.x + 0.0, door.y + 0.0, door.z + 0.0)
                    SetEntityCoords(ped, door.x + 0.0, door.y + 0.0, door.z + 0.0)
                    if door.heading then SetEntityHeading(ped, door.heading + 0.0) end
                    print(('basic-gamemode: back at the hospital door, from %.1f %.1f %.1f'):format(pos.x, pos.y, pos.z))
                end
                died = false
            elseif GetGameTimer() - aliveSince > 15000 then
                died = false  -- came back somewhere else
            end
        end
    end
end)
