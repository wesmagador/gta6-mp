-- vimp-speedometer, client side: while the player drives (or rides, with Config.Passengers), the vehicle's speed,
-- which way it goes, its top speed and its health go to the page every Config.UpdateMs. GTA VI has no natives for
-- the revs or the gear, so the page works them out from the speed like an automatic gearbox.

local function setup()
	SendNUIMessage({
		type = 'setup',
		units = Config.Units == 'mph' and 'mph' or 'kmh',
		position = Config.Position or 'bottom-right',
		offsetX = tonumber(Config.OffsetX) or 40,
		offsetY = tonumber(Config.OffsetY) or 40,
		scale = tonumber(Config.Scale) or 1.0,
		accent = Config.Accent or '#ff4f8b',
	})
end

-- The vehicle the player drives (or rides, with Config.Passengers), and why not when it is 0.
-- GTA VI's GET_PED_IN_VEHICLE_SEAT does not always find the player in its seat (VI:MP's own sync takes a player
-- it finds in no seat as the driver): only a player found in a passenger seat counts as a passenger.
local function vehicleOf(ped)
	if ped == 0 then return 0, 'no ped' end
	if IsEntityDead(ped) then return 0, 'dead' end
	if not IsPedInAnyVehicle(ped, false, false, false) then return 0, 'on foot' end
	local veh = GetVehiclePedIsUsing(ped, false)
	if not veh or veh == 0 then return 0, 'no vehicle' end
	if not Config.Passengers then
		for seat = 0, 14 do
			if GetPedInVehicleSeat(veh, seat) == ped then return 0, 'passenger (seat ' .. seat .. ')' end
		end
	end
	return veh
end

-- The game's pause menu (Escape) is up. VI:MP clients after 0.2.9-beta.4 tell it (IsPauseMenuActive); an older
-- client has no answer, and then it never counts.
local function pauseMenu()
	local ok, up = pcall(function() return IsPauseMenuActive() end)
	return ok and up == true
end

-- Shown at once; hidden only once the player has not been driving for HIDE_MS, so one frame in which the game
-- does not answer does not blink it away (12-13: it came and went while driving).
local HIDE_MS = 800

CreateThread(function()
	setup()
	local shown, every = false, math.max(30, tonumber(Config.UpdateMs) or 60)
	local lastVeh, lostAt = 0, 0
	while true do
		local veh, why = vehicleOf(PlayerPedId())
		if veh ~= 0 and IsScreenFadedOut() then veh, why = 0, 'screen faded out' end
		local paused = veh ~= 0 and pauseMenu()
		if paused then veh, why = 0, 'pause menu' end
		local now = GetGameTimer()
		if veh ~= 0 then
			lostAt = 0
			if veh ~= lastVeh then
				lastVeh = veh
				-- What the game says of this car, once, for whoever tunes the bars (the log).
				print(('speedometer: shown, vehicle %s, engine %s, body %s, top speed %s m/s'):format(tostring(veh),
					tostring(GetVehicleEngineHealth(veh)), tostring(GetVehicleBodyHealth(veh)), tostring(GetVehicleEstimatedMaxSpeed(veh))))
			end
			local along = GetEntitySpeedVector(veh, true)  -- the vehicle's own axes: y is forwards
			SendNUIMessage({
				type = 'car',
				speed = GetEntitySpeed(veh),
				forward = along and along.y or 0.0,
				top = GetVehicleEstimatedMaxSpeed(veh),
				engine = GetVehicleEngineHealth(veh),
				body = GetVehicleBodyHealth(veh),
			})
			shown = true
			Wait(every)
		else
			if shown then
				if lostAt == 0 then lostAt = now end
				if paused or now - lostAt >= HIDE_MS then
					shown, lastVeh, lostAt = false, 0, 0
					print(('speedometer: hidden (%s)'):format(why or '?'))
					SendNUIMessage({ type = 'hide' })
				end
				Wait(every)
			else
				Wait(250)
			end
		end
	end
end)

-- The page loads after the first message may have gone: it asks again.
RegisterNUICallback('ready', function(_, cb)
	setup()
	cb({})
end)
