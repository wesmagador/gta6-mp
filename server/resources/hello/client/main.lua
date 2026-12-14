-- Client: typing /hello asks the server to greet everyone.
RegisterCommand(Hello.command, function()
    TriggerServerEvent('hello:ask', GetEntityCoords(PlayerPedId()))
end, false)

RegisterNetEvent('hello:greeting', function(name, text)
    print(('%s: %s'):format(name, text))
end)
