-- vimp-loadscreen, client side. VI:MP shows the page from the first moment of the join, before the player is let in
-- (fxmanifest.lua's `loadscreen`), with what the launcher was told of the server and the server's steps. Once this
-- script runs it tells the page how far the join is and closes it when every resource the server runs has started
-- and the player is in the world: at least Config.MinSeconds after this script started, at most Config.MaxSeconds.
-- With Config.ManualShutdown a script of the server closes it instead.
-- While it shows, VI:MP draws none of its own interface over it and the game gets no keys.

local TICK_MS = 200
-- The world counts as ready once the screen has been faded in, with the player's ped there, for this long: a spawn
-- right after joining fades out and in again.
local WORLD_SETTLE_MS = 1500
-- The page fades out in this long (style.css, .screen.gone).
local FADE_MS = 700

-- A VI:MP that does not show loading screens (before they came) has no page for this resource: nothing to do.
if not SendLoadingScreenMessage or not VimpIsLoadingScreenShown or not VimpIsLoadingScreenShown() then return end

local startedAt = GetGameTimer()
local closing = false
local info -- what the server says of itself (server.lua), nil until it answers
local seen = {} -- resources seen started
local seenCount = 0
local worldSince = 0

local function send(msg) SendLoadingScreenMessage(msg) end

local function try(fn, ...)
	local ok, r = pcall(fn, ...)
	if ok then return r end
	return nil
end

local function close(why)
	if closing then return end
	closing = true
	print(('vimp-loadscreen: closing (%s) after %.1f s'):format(why, (GetGameTimer() - startedAt) / 1000))
	send({ type = 'hide' })
	SetTimeout(FADE_MS, function()
		ShutdownLoadingScreenNui()
		TriggerEvent('vimp-loadscreen:closed', why)
	end)
end

AddEventHandler('vimp-loadscreen:shutdown', function() close('a script asked') end)
exports('Shutdown', function() close('a script asked') end)
exports('IsShown', function() return not closing and VimpIsLoadingScreenShown() end)

RegisterNetEvent('vimp-loadscreen:info', function(i)
	if type(i) ~= 'table' then return end
	info = i
	send({ type = 'info', hostname = i.hostname, desc = i.desc, tags = i.tags, players = i.players, max = i.max,
		total = type(i.resources) == 'table' and #i.resources or 0 })
end)

local function worldReady(now)
	local ped = try(PlayerPedId) or 0
	local faded = try(IsScreenFadedIn)
	if ped ~= 0 and faded == true then
		if worldSince == 0 then worldSince = now end
		return now - worldSince >= WORLD_SETTLE_MS
	end
	worldSince = 0
	return false
end

CreateThread(function()
	send({
		type = 'setup',
		title = Config.Title,
		tagline = Config.Tagline,
		background = Config.Background,
		logo = Config.Logo,
		accent = Config.Accent or '#ff4f8b',
		tips = Config.Tips or {},
		tipSeconds = tonumber(Config.TipSeconds) or 8,
		links = Config.Links or {},
		player = try(GetPlayerName, try(PlayerId) or 0),
		address = try(GetCurrentServerEndpoint),
	})
	send({ type = 'log', line = 'In: starting the server\'s resources' })
	TriggerServerEvent('vimp-loadscreen:hello')

	local minMs = math.max(0, tonumber(Config.MinSeconds) or 4) * 1000
	local maxMs = math.max(10, tonumber(Config.MaxSeconds) or 120) * 1000
	local last = ''
	while not closing do
		-- Closed by VI:MP (refused, the connection dropped, its own time limit): nothing more to do.
		if not VimpIsLoadingScreenShown() then return end
		local now = GetGameTimer()
		local elapsed = now - startedAt

		-- The resources the server runs, as they start here.
		local total = info and type(info.resources) == 'table' and #info.resources or 0
		if info and type(info.resources) == 'table' then
			for _, name in ipairs(info.resources) do
				if not seen[name] and GetResourceState(name) == 'started' then
					seen[name] = true
					seenCount = seenCount + 1
					send({ type = 'log', line = 'Started ' .. name })
				end
			end
		end
		-- A server that never answers: its count is not known, and the resources do not hold the page.
		local resourcesDone = (info ~= nil and seenCount >= total) or (info == nil and elapsed > 10000)
		local world = worldReady(now)

		local phase = not resourcesDone and 'resources' or (not world and 'world' or 'ready')
		local resFrac = total > 0 and math.min(1, seenCount / total) or (resourcesDone and 1 or 0)
		local worldFrac = world and 1 or (worldSince > 0 and math.min(0.9, (now - worldSince) / WORLD_SETTLE_MS) or 0)
		local progress = 0.15 + 0.55 * resFrac + 0.3 * (resourcesDone and worldFrac or 0)
		if phase == 'ready' and Config.ManualShutdown then phase = 'waiting' end

		local state = ('%s|%d|%d|%.2f'):format(phase, seenCount, total, progress)
		if state ~= last then
			last = state
			send({ type = 'state', phase = phase, started = seenCount, total = total, progress = progress })
		end

		if elapsed >= maxMs then
			close('it was up for Config.MaxSeconds')
		elseif phase == 'ready' and elapsed >= minMs then
			send({ type = 'state', phase = 'ready', started = seenCount, total = total, progress = 1 })
			close('every resource started and the player is in the world')
		end
		Wait(TICK_MS)
	end
end)
