-- Server: sends the greeting to every player.
RegisterNetEvent('hello:ask', function(coords)
    local src = source
    print(('%s asked for a greeting at %s'):format(GetPlayerName(src), tostring(coords)))
    TriggerClientEvent('hello:greeting', -1, GetPlayerName(src), GetConvar('hello_greeting', 'hello'))
end)

AddEventHandler('playerDropped', function(reason)
    print(('%s left: %s'):format(GetPlayerName(source), reason))
end)
