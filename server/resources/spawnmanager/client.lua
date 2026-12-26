-- spawnmanager: spawn points, spawnPlayer and auto-respawn after death, with the exports of FiveM's resource, so
-- that a gamemode written for it can call them. It does nothing on its own: VI:MP places freeroam players itself
-- (vimp_spawn), and with no spawn point added a player stays where the game put them.
--
-- Taken from vimp (gecko-vimp), https://github.com/Geckomacabre/vimp, commit c4a47fe,
-- resources/[system]/spawnmanager/spawnmanager.lua. Copyright (c) the vimp contributors, GPL-3.0-or-later.
-- Changed for VI:MP: the natives by VI:MP's names, the ground at the spawn point is asked for before the player is
-- moved there, spawnPlayer sets the heading and applies the spawn point's model, and a dead player is brought back
-- here (config.lua) instead of waiting for the game's hospital.

local spawnPoints = {}
local nextId = 1
local autoSpawn = false
local autoSpawnCallback = nil
local spawned = false

local function addSpawnPoint(sp)
    if type(sp) ~= 'table' or not tonumber(sp.x) or not tonumber(sp.y) or not tonumber(sp.z) then
        error('addSpawnPoint: needs x, y and z')
    end
    local id = nextId
    nextId = nextId + 1
    spawnPoints[#spawnPoints + 1] = {
        idx = id,
        x = sp.x + 0.0, y = sp.y + 0.0, z = sp.z + 0.0,
        heading = (sp.heading or 0) + 0.0,
        model = sp.model,
    }
    return id
end

local function removeSpawnPoint(id)
    for i = #spawnPoints, 1, -1 do
        if spawnPoints[i].idx == id then table.remove(spawnPoints, i) end
    end
end

local function loadSpawns(text)
    local data = json.decode(text)
    if type(data) ~= 'table' or type(data.spawns) ~= 'table' then error('loadSpawns: expected {"spawns": [...]}') end
    for _, sp in ipairs(data.spawns) do addSpawnPoint(sp) end
end

local function pickSpawn(index)
    if type(index) == 'table' then return index end
    if #spawnPoints == 0 then return nil end
    for _, sp in ipairs(spawnPoints) do
        if sp.idx == index then return sp end
    end
    return spawnPoints[math.random(1, #spawnPoints)]
end

-- A model is a 64-bit key in GTA VI: "0x" + 16 hex digits, or an integer (joaat names are 32-bit and do not fit).
local function modelKey(model)
    return math.tointeger(tonumber(model))
end

-- The player's body becomes `model`, unless it is that model already. Waits (at most 10 s) until the client has
-- made the new body: PlayerPedId() is the new ped after. On foot only (SetPlayerModel refuses in a vehicle).
local function applyModel(model)
    local key = modelKey(model)
    if not key or key == 0 then return false end
    if GetEntityModel(PlayerPedId()) == key then return true end
    local deadline = GetGameTimer() + 10000
    while not SetPlayerModel(PlayerId(), model) do
        if GetGameTimer() > deadline then return false end
        Wait(50)
    end
    while GetPlayerModelChangeState() == 1 and GetGameTimer() < deadline do Wait(50) end
    return GetPlayerModelChangeState() == 2
end

local function placeAt(sp)
    local ped = PlayerPedId()
    RequestCollisionAtCoord(sp.x + 0.0, sp.y + 0.0, sp.z + 0.0)
    SetEntityCoords(ped, sp.x + 0.0, sp.y + 0.0, sp.z + 0.0)
    SetEntityHeading(ped, (sp.heading or 0.0) + 0.0)
end

-- spawnPlayer(spawn index or spawn table, callback(spawn))
local function spawnPlayer(spawnIdx, cb)
    local sp = pickSpawn(spawnIdx)
    -- Moved first: the place loads around the player while the model does.
    if sp and sp.x then placeAt(sp) end
    if sp and sp.model then
        if not applyModel(sp.model) then print(('spawnmanager: could not change the player to %s'):format(tostring(sp.model))) end
        if sp.x then placeAt(sp) end  -- the new body, exactly there
    end
    if not (sp and sp.x) then
        local ped = PlayerPedId()
        local c = GetEntityCoords(ped)
        sp = { x = c.x, y = c.y, z = c.z, heading = GetEntityHeading(ped), model = sp and sp.model }
    end
    spawned = true
    TriggerEvent('playerSpawned', sp)
    if cb then cb(sp) end
end

exports('addSpawnPoint', addSpawnPoint)
exports('removeSpawnPoint', removeSpawnPoint)
exports('loadSpawns', loadSpawns)
exports('spawnPlayer', spawnPlayer)
exports('setAutoSpawn', function(on) autoSpawn = on and true or false end)
exports('setAutoSpawnCallback', function(cb) autoSpawnCallback = cb end)
exports('forceRespawn', function() spawned = false end)
exports('getSpawnPoints', function() return spawnPoints end)

local function isDead()
    local ped = PlayerPedId()
    return ped ~= 0 and IsEntityDead(ped)
end

-- Slower than this (m/s) a body is at rest: one that floats in the sea still moves a little.
local AT_REST = 3.0

-- Whether the body can be brought back now: not one still thrown or falling, but one in a vehicle at any speed (it is
-- taken out, and the wreck may roll on for longer than the game waits).
local function canRevive()
    local ped = PlayerPedId()
    return IsPedInAnyVehicle(ped, false) or GetEntitySpeed(ped) <= AT_REST
end

-- Brings the dead player back where they lie, without the wait for the game's own hospital: on foot, in a vehicle (they
-- are taken out of it) or in the water. True once the player is alive.
local function revive()
    local ped = PlayerPedId()
    ResurrectPed(ped)
    local deadline = GetGameTimer() + 1000
    while isDead() do
        if GetGameTimer() > deadline then return false end
        Wait(50)
    end
    ped = PlayerPedId()
    SetEntityHealth(ped, GetEntityMaxHealth(ped, false), 0, false, false)
    ClearPedTasksImmediately(ped, false, false)
    return true
end

local function autoSpawnNow()
    spawned = true
    if autoSpawnCallback then autoSpawnCallback() else spawnPlayer() end
end

-- After a revive the game may still finish its own death: a fade out, then the hospital. A player it takes away like
-- that within these seconds is spawned again, once.
local GAME_DEATH_MS = 10000
local AWAY = 100.0
local GAME_BACK_MS = 15000  -- the longest its black screen is waited for

CreateThread(function()
    local deadSince, tried, backSince = nil, false, nil
    local watchUntil, watchAt, faded = nil, nil, false
    while true do
        Wait(100)
        if not autoSpawn then
            deadSince, tried, watchUntil, backSince = nil, false, nil, nil
        elseif isDead() then
            watchUntil, backSince = nil, nil
            deadSince = deadSince or GetGameTimer()
            -- One try: when it does not work the game brings the player back itself, and we spawn them after.
            if not tried and GetGameTimer() - deadSince >= Config.RespawnDelay and canRevive() then
                tried = true
                if revive() then
                    deadSince, tried = nil, false
                    autoSpawnNow()
                    watchUntil, watchAt, faded = GetGameTimer() + GAME_DEATH_MS, GetEntityCoords(PlayerPedId()), false
                else
                    print('spawnmanager: the game brings the player back')
                end
            end
        elseif PlayerPedId() ~= 0 and deadSince then
            -- The game brought the player back: they are alive while the screen is still black, and it puts them at its
            -- hospital until it fades in. Moved earlier, they end at the hospital.
            backSince = backSince or GetGameTimer()
            if (IsScreenFadedIn() and not GetIsLoadingScreenActive()) or GetGameTimer() - backSince > GAME_BACK_MS then
                deadSince, tried, backSince = nil, false, nil
                autoSpawnNow()
                watchUntil, watchAt, faded = GetGameTimer() + GAME_DEATH_MS, GetEntityCoords(PlayerPedId()), false
            end
        elseif PlayerPedId() ~= 0 and not spawned then
            autoSpawnNow()
        elseif watchUntil then
            if GetGameTimer() > watchUntil then
                watchUntil = nil
            elseif IsScreenFadedOut() then
                faded = true
            elseif faded then
                local c = GetEntityCoords(PlayerPedId())
                if math.sqrt((c.x - watchAt.x) ^ 2 + (c.y - watchAt.y) ^ 2) > AWAY then autoSpawnNow() end
                watchUntil = nil
            end
        end
    end
end)
