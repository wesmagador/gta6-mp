-- vimp-loadscreen, server side: what the page says of the server, asked for once by each player as it joins.

local function started()
	local list = {}
	for i = 0, GetNumResources() - 1 do
		local name = GetResourceByFindIndex(i)
		if name and GetResourceState(name) == 'started' then list[#list + 1] = name end
	end
	return list
end

RegisterNetEvent('vimp-loadscreen:hello', function()
	local src = source
	local max = GetConvarInt('sv_maxclients', 0)
	if max <= 0 then max = GetConvarInt('sv_maxClients', 0) end
	TriggerClientEvent('vimp-loadscreen:info', src, {
		hostname = GetConvar('sv_hostname', ''),
		desc = GetConvar('sv_projectDesc', ''),
		tags = GetConvar('tags', ''),
		players = #GetPlayers(),
		max = max,
		-- Every resource the server runs goes to the player (each one starts in its game, scripts or not): the page
		-- counts them as they start.
		resources = started(),
	})
end)
