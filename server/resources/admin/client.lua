-- admin: puts our player where the server says (/tp, /bring). The player is held still for a moment while the
-- ground there is loaded; a car left behind stays where it was.

local moving = false

RegisterNetEvent('admin:teleport', function(x, y, z)
    if moving then return end
    moving = true
    local ped = PlayerPedId()
    -- A metre and a half to the side, so as not to land inside the other player.
    x, y, z = x + 1.5, y + 0.0, z + 0.5
    RequestCollisionAtCoord(x, y, z)
    SetEntityCoords(ped, x, y, z)
    FreezeEntityPosition(ped, true)
    local until_ = GetGameTimer() + 1500
    while GetGameTimer() < until_ do
        RequestCollisionAtCoord(x, y, z)
        Wait(100)
    end
    FreezeEntityPosition(ped, false)
    moving = false
    print(('admin: moved to %.1f %.1f %.1f'):format(x, y, z))
end)
