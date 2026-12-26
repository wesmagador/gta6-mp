-- voice: VI:MP's voice chat, as a resource like any other. VI:MP itself only carries voice (the microphone, Opus,
-- the server's relay and FiveM's Mumble natives); this resource decides who hears whom and draws the voice HUD.
-- pma-voice, or a voice resource of your own, can take its place: VI:MP opens the microphone only while one of the
-- server's resources uses those natives.
--
-- Convars (server.cfg, setr so the players get them):
--   setr voice_range 15     metres you are heard at

local function range()
    local r = tonumber(GetConvar('voice_range', '15')) or 15
    if r < 1 then r = 1 elseif r > 100 then r = 100 end  -- the server caps it at 100 m
    return r + 0.0
end

-- Proximity chat: everyone within voice_range hears us. Setting it is what turns voice on in this game.
CreateThread(function()
    local applied
    while true do
        local r = range()
        if r ~= applied then
            MumbleSetTalkerProximity(r)
            applied = r
        end
        Wait(2000)
    end
end)

-- The HUD, bottom right: drawn with VI:MP's resource drawing (DrawVimpText / DrawVimpRect). A server with a voice
-- HUD of its own changes this file (GetVimpVoiceState gives what to show).

local CREAM, MIST, OK, WARN, DANGER, PLATE = 0xFFF3E4, 0xC9C2D6, 0x7EE0A8, 0xF2C14E, 0xFF6B6B, 0x1C1730
local talkSince, loudAt = 0, 0

-- What became of our voice while we talk, and its colour.
local function status(s, now)
    if s.serverMuted and s.ackAgo >= 0 and s.ackAgo < 900 then return 'THE SERVER MUTED YOU', DANGER end
    if s.ackAgo >= 0 and s.ackAgo < 900 then
        if s.heardBy > 0 then return ('HEARD BY %d PLAYER%s'):format(s.heardBy, s.heardBy == 1 and '' or 'S'), OK end
        return 'NOBODY IN RANGE HEARS YOU', WARN
    end
    if now - talkSince < 900 then return 'SENDING', MIST end
    if s.ackAgo >= 0 then return 'NO REPLY FROM THE SERVER', DANGER end
    return 'SENDING TO THE SERVER', MIST
end

local function talkers()
    local me, names = PlayerId(), {}
    for _, p in ipairs(GetActivePlayers()) do
        if p ~= me and MumbleIsPlayerTalking(p) then names[#names + 1] = GetPlayerName(p) end
    end
    table.sort(names)
    return names
end

local function line(text, y, colour, size)
    local w = MeasureVimpText(text, size, 'plain')
    DrawVimpRect(1896 - w - 20, y - 4, w + 20, size + 12, PLATE, 0.82)
    DrawVimpText(text, 1886, y, size, 'plain', colour, 1, 2)
end

CreateThread(function()
    -- A client without the drawing natives (older than this resource): try again now and then, quietly.
    local canDraw = false
    while true do
        local s = GetVimpVoiceState()
        if not s then
            talkSince = 0
            Wait(250)
        elseif not canDraw then
            canDraw = pcall(DrawVimpRect, 0, 0, 0, 0, 0, 0)
            if not canDraw then Wait(5000) end
        else
            local now = GetGameTimer()
            if s.micLevel > 0.004 then loudAt = now end
            if s.talking and talkSince == 0 then talkSince, loudAt = now, now end
            if not s.talking then talkSince = 0 end
            local y = 900
            if s.talking then
                local text, colour = status(s, now)
                if now - talkSince > 1200 and now - loudAt > 1200 then text, colour = 'THE MICROPHONE HEARS NOTHING', WARN end
                line('TALKING  ·  ' .. text, y, colour, 18)
            else
                line(s.mode == 'open' and 'OPEN MIC' or ('PUSH ' .. s.key .. ' TO TALK'), y, MIST, 16)
            end
            if s.muted then y = y - 32; line('MUTED BY A SCRIPT', y, DANGER, 16) end
            if s.monitor then y = y - 32; line('YOU HEAR YOURSELF (SETTINGS)', y, WARN, 16) end
            for _, name in ipairs(talkers()) do
                y = y - 32
                line(name, y, CREAM, 16)
            end
            Wait(0)
        end
    end
end)
