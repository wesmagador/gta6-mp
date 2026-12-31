-- tp-amigo: menu de teleporte. Home abre e fecha; setas escolhem; Enter vai; Backspace ou Esc fecha.
-- Nao usa F4 (menu do ViceHook) nem F2, F3, F8, F11, T e N (teclas do VI:MP).

local VK_BACK, VK_RETURN, VK_ESCAPE, VK_UP, VK_DOWN = 0x08, 0x0D, 0x1B, 0x26, 0x28
local ROWS = 10
local PLATE, CREAM, MIST, PINK = 0x1C1730, 0xFFF3E4, 0xC9C2D6, 0xFF5FA2

local open, players, selected = false, nil, 1
local moving = false

local function distance(d)
    if d < 0 then return '' end
    if d >= 1000 then return ('%.1f km'):format(d / 1000) end
    return ('%.0f m'):format(d)
end

-- O texto do HUD aceita no maximo 256 bytes.
local function short(name)
    name = tostring(name)
    if #name <= 48 then return name end
    local cut = utf8.offset(name, 0, 48) or 48
    return name:sub(1, cut - 1) .. '...'
end

local function draw()
    local n = players and #players or 0
    local shown = math.max(1, math.min(n, ROWS))
    local x, y, w = 60, 300, 460
    DrawVimpRect(x, y, w, 88 + shown * 34, PLATE, 0.9)
    DrawVimpText('TELEPORTAR ATE', x + 18, y + 12, 22, 'plain', PINK, 1, 0)
    if n == 0 then
        local text = players and 'Nenhum outro jogador online' or 'Carregando...'
        DrawVimpText(text, x + 18, y + 50, 19, 'plain', MIST, 1, 0)
    end
    local first = math.max(1, math.min(selected - ROWS // 2, n - ROWS + 1))
    for i = first, math.min(n, first + ROWS - 1) do
        local p, ry = players[i], y + 46 + (i - first) * 34
        if i == selected then DrawVimpRect(x + 8, ry, w - 16, 32, PINK, 0.35) end
        DrawVimpText(('#%d  %s'):format(p.id, short(p.name)), x + 18, ry + 5, 19, 'plain', CREAM, 1, 0)
        DrawVimpText(distance(p.dist), x + w - 18, ry + 5, 19, 'plain', MIST, 1, 2)
    end
    DrawVimpText('Setas: escolher   Enter: ir   Home: fechar', x + 18, y + 58 + shown * 34, 15, 'plain', MIST, 1, 0)
end

-- Durante a criacao do personagem nao abre.
local creating = false
AddEventHandler('vimp_criador:estado', function(on) creating = on end)

local function show()
    if open or creating then return end
    open, players, selected = true, nil, 1
    TriggerServerEvent('tpamigo:list')
    CreateThread(function()
        SetGameKeyboardBlocked(true)
        while open do
            local n = players and #players or 0
            if IsRawKeyPressed(VK_BACK) or IsRawKeyPressed(VK_ESCAPE) then
                open = false
            elseif n > 0 then
                if IsRawKeyPressed(VK_UP) then selected = (selected - 2) % n + 1 end
                if IsRawKeyPressed(VK_DOWN) then selected = selected % n + 1 end
                if IsRawKeyPressed(VK_RETURN) then
                    TriggerServerEvent('tpamigo:request', players[selected].id)
                    open = false
                end
            end
            draw()
            Wait(0)
        end
        -- So devolve o teclado depois de soltar a tecla, para o jogo nao abrir a pausa.
        while IsRawKeyDown(VK_ESCAPE) or IsRawKeyDown(VK_RETURN) or IsRawKeyDown(VK_BACK) do Wait(0) end
        if not open then SetGameKeyboardBlocked(false) end
    end)
end

RegisterCommand('tpmenu', function()
    if open then open = false else show() end
end, false)
RegisterKeyMapping('tpmenu', 'Teleportar ate um jogador', 'keyboard', 'HOME')

RegisterNetEvent('tpamigo:open', show)

RegisterNetEvent('tpamigo:players', function(list)
    players = type(list) == 'table' and list or {}
    selected = 1
end)

RegisterNetEvent('tpamigo:go', function(name, x, y, z)
    if moving then return end
    moving = true
    -- O carro vai junto so quando quem teleporta esta dirigindo.
    local entity = PlayerPedId()
    if IsPedInAnyVehicle(entity, false, false, false) then
        local vehicle = GetVehiclePedIsIn(entity, false)
        if vehicle ~= 0 and GetPedInVehicleSeat(vehicle, -1) == entity then entity = vehicle end
    end
    x, y, z = x + 2.5, y + 2.5, z + 0.8
    RequestCollisionAtCoord(x, y, z)
    SetEntityCoords(entity, x, y, z)
    FreezeEntityPosition(entity, true)
    local deadline = GetGameTimer() + 1500
    while GetGameTimer() < deadline do
        RequestCollisionAtCoord(x, y, z)
        Wait(100)
    end
    FreezeEntityPosition(entity, false)
    moving = false
    print(('teleportado ate %s (%.1f, %.1f, %.1f)'):format(tostring(name), x, y, z))
end)
