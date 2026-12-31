-- vimp-online (client): sincroniza HUD (GTA$, nivel, RP, bonus semanal) e entrega veiculos da garagem
-- e poe o jogador como estava neste servidor (o personagem fica no servidor).

local FALLBACK_CAR_KEY = 0xC5DFEB180225A12A
local lastGarageVeh = 0

local function nui(msg)
    if type(SendNUIMessage) == 'function' then
        pcall(SendNUIMessage, msg)
    end
end

local function deleteEntitySafe(ent)
    if not ent or ent == 0 then return end
    if type(DeleteVehicle) == 'function' then pcall(DeleteVehicle, ent) end
    if type(DeleteEntity) == 'function' then pcall(DeleteEntity, ent) end
end

local function headingDegOf(ent)
    local h = GetEntityHeading(ent) or 0.0
    if math.abs(h) <= 6.2832 + 0.01 then h = math.deg(h) end
    return (h + 360.0) % 360.0
end

CreateThread(function()
    Wait(2000)
    TriggerServerEvent('vimp_online:ready')
end)

-- O personagem ---------------------------------------------------------------------------------------------------

local carried = {}   -- [hash] = true: armas que ja estiveram na mao ou que o servidor devolveu
local keeps = false  -- o jogo ja tem o personagem
local meu            -- o personagem criado (vimp-criador): { modelo, refs, roupa }

local function worldUp()
    local ped = PlayerPedId()
    return ped ~= 0 and not GetIsLoadingScreenActive() and IsScreenFadedIn()
end

local function waitFor(ms, ready)
    local till = GetGameTimer() + ms
    while not ready() do
        if GetGameTimer() >= till then return false end
        Wait(100)
    end
    return true
end

-- O VI:MP poe o jogador em vimp_spawn ate uns 4 s depois de o mundo aparecer; so depois disso e a vez deste.
local assentou = false
local function settled()
    if assentou then return end
    local since
    while true do
        if worldUp() then
            since = since or GetGameTimer()
            if GetGameTimer() - since >= 4500 then assentou = true return end
        else
            since = nil
        end
        Wait(100)
    end
end

local function place(c)
    local x, y, z = c.x + 0.0, c.y + 0.0, c.z + 0.0
    local ped = PlayerPedId()
    -- (Ja esta la, quando so este resource reiniciou.)
    local at = GetEntityCoords(ped)
    if math.sqrt((at.x - x) ^ 2 + (at.y - y) ^ 2) < 80.0 then return end
    pcall(FreezeEntityPosition, ped, true)
    RequestCollisionAtCoord(x, y, z)
    SetEntityCoords(ped, x, y, z)
    SetEntityHeading(ped, (c.h or 0.0) + 0.0)
    local ground
    waitFor(12000, function()
        RequestCollisionAtCoord(x, y, z)
        local ok, found, at = pcall(GetGroundZFor_3dCoord, x, y, z + 1.0)
        if ok and found then ground = at end
        return ground ~= nil
    end)
    -- Quem saiu voando volta no chao. (Sobre a agua o chao e o fundo.)
    if ground and ground > -0.5 and z - ground > 3.0 then SetEntityCoords(PlayerPedId(), x, y, ground + 1.0) end
    pcall(FreezeEntityPosition, PlayerPedId(), false)
end

-- O modelo, o rosto exato (refs: o mesmo sorteio do jogo) e a roupa. Devolve se o corpo ficou o certo.
-- `inteiro`: o rosto tambem, se o modelo ja for o certo.
local function dress(c, inteiro)
    local model = math.tointeger(tonumber(c.model))
    local outro = model and model ~= 0 and GetEntityModel(PlayerPedId()) ~= model
    if outro or (inteiro and model and model ~= 0) then
        if outro and waitFor(10000, function() return SetPlayerModel(PlayerId(), c.model) end) then
            waitFor(15000, function() local s = GetPlayerModelChangeState() return s == 2 or s == -1 end)
        end
        local refs = type(c.criado) == 'table' and c.criado.refs
        if refs and SetPlayerOutfitRefs and GetEntityModel(PlayerPedId()) == model then
            for _ = 1, 3 do
                if waitFor(5000, function() return (SetPlayerOutfitRefs(refs)) end) then
                    waitFor(16000, function() local s = GetPlayerOutfitRefsState() return s == 2 or s == -1 end)
                    if GetPlayerOutfitRefsState() == 2 then break end
                end
            end
        end
    end
    -- (A roupa e do corpo para o qual foi guardada.)
    local same = not model or GetEntityModel(PlayerPedId()) == model
    if same and type(c.clothes) == 'table' and #c.clothes > 0 then
        local items, variants = {}, {}
        for i, piece in ipairs(c.clothes) do items[i], variants[i] = piece[1], piece[2] end
        waitFor(10000, function() return (SetPlayerOutfit(items, variants)) end)
    end
    return same
end

local function restore(c, inteiro)
    if type(c.x) == 'number' and type(c.y) == 'number' and type(c.z) == 'number' then place(c) end
    dress(c, inteiro)
    for _, w in ipairs(type(c.weapons) == 'table' and c.weapons or {}) do
        local ok, gave = pcall(GiveWeaponToPed, PlayerPedId(), w)
        if ok and gave then carried[w] = true end
        Wait(100)
    end
    if type(c.health) == 'number' and c.health > 0 then
        local now = GetEntityHealth(PlayerPedId())
        if now and now > c.health then pcall(SetEntityHealth, PlayerPedId(), math.floor(c.health)) end
    end
end

RegisterNetEvent('vimp_online:character', function(c, inteiro)
    CreateThread(function()
        settled()
        keeps, meu = false, nil
        if type(c) == 'table' then
            local ok, why = pcall(restore, c, inteiro)
            if not ok then print('[online] o personagem nao voltou inteiro: ' .. tostring(why)) end
            -- (A capa do vimp-criador sai: o que se ve ja e o personagem.)
            TriggerEvent('vimp_criador:chegou')
            -- (A roupa e lida uma vez por segundo, e leva um pouco a carregar.)
            Wait(4000)
            if type(c.criado) == 'table' then
                meu = { model = c.model, key = math.tointeger(tonumber(c.model)), criado = c.criado, clothes = c.clothes }
            end
        end
        keeps = true
        TriggerEvent('vimp_criador:chegou')
        TriggerServerEvent('vimp_online:restored')
    end)
end)

RegisterNetEvent('vimp_online:solta', function() keeps, meu = false, nil end)

local dressing = false

-- O jogo pode devolver o corpo dele (ao morrer, ou na troca entre os dois da historia): o personagem criado volta.
CreateThread(function()
    local fora, falhas = 0, 0
    while true do
        Wait(1000)
        local ped = PlayerPedId()
        if not keeps or not meu or ped == 0 then
            fora, falhas = 0, 0
        elseif GetEntityModel(ped) == meu.key then
            fora, falhas = 0, 0
        elseif IsEntityDead(ped) then
            fora, falhas = 0, 0
        else
            fora = fora + 1
            -- (Trocar de corpo so da a pe, e nada de insistir para sempre se este jogo nao o faz.)
            if fora >= 3 and falhas < 5 and not IsPedInAnyVehicle(ped, false) then
                dressing = true
                local ok, certo = pcall(dress, meu)
                fora, falhas = 0, (ok and certo) and 0 or falhas + 1
                Wait(4000)
                dressing = false
            end
        end
    end
end)

-- Roupa e armas, quando mudam.
CreateThread(function()
    local told, weaponsAt, right = nil, 0, 0
    while true do
        Wait(1000)
        local ped = PlayerPedId()
        -- (Com outro corpo, a roupa que se le nao e a do personagem; e logo depois da troca ainda e a do outro.)
        right = (not meu or (ped ~= 0 and not dressing and GetEntityModel(ped) == meu.key)) and right + 1 or 0
        if keeps and ped ~= 0 and not IsEntityDead(ped) and right > 4 then
            local ok, armed, held = pcall(GetCurrentPedWeapon, ped, true)
            held = ok and armed and math.tointeger(tonumber(held))
            if held and held ~= 0 then carried[held & 0xFFFFFFFF] = true end
            if GetGameTimer() - weaponsAt >= 10000 then
                weaponsAt = GetGameTimer()
                local clothes, weapons, said = {}, {}, {}
                for _, piece in ipairs(GetPlayerOutfit() or {}) do
                    if #clothes < 64 and piece.hash ~= 0 then
                        clothes[#clothes + 1] = { piece.hash & 0xFFFFFFFF, (piece.variant or 0) & 0xFFFFFFFF, (piece.category or 0) & 0xFFFFFFFF }
                    end
                end
                for w in pairs(carried) do
                    local asked, has = pcall(HasPedGotWeapon, ped, w, 0, false)
                    if asked and not has then
                        carried[w] = nil
                    elseif #weapons < 48 then
                        weapons[#weapons + 1] = w
                    end
                end
                table.sort(weapons)
                for _, piece in ipairs(clothes) do said[#said + 1] = piece[1] .. ':' .. piece[2] end
                said = table.concat(said, ',') .. '|' .. table.concat(weapons, ',')
                if said ~= told then
                    told = said
                    if meu and #clothes > 0 then meu.clothes = clothes end
                    TriggerServerEvent('vimp_online:look', clothes, weapons)
                end
            end
        end
    end
end)

RegisterNetEvent('vimp_online:profile', function(data)
    if type(data) ~= 'table' then return end
    nui({
        type = 'profile',
        cash = data.cash or 0,
        rp = data.rp or 0,
        level = data.level or 1,
        nextRp = data.nextRp or 800,
        bonusBadge = data.bonusBadge or '',
    })
end)

-- O HUD do online: aparece com o do jogo --------------------------------------------------------------------------

-- O cliente do Kaliw diz quando, em que canto e abaixo do que (vimp_client_hud_*). Sem ele, o plugin olha o botao.
local REVEAL_HUD = 0xCF8A4ECA -- INPUT_REVEAL_HUD, a acao do jogo: vale para teclado, Xbox e PlayStation
local PAD_DOWN = 0x0002
local HUD_MS = 8000
local hudTill = 0

local function pressed(by)
    local paused, focused = IsPauseMenuActive(), IsNuiFocused()
    print(('[online] HUD pedido por %s (pausa %s, pagina %s)'):format(by, tostring(paused), tostring(focused)))
    if not paused and not focused then hudTill = GetGameTimer() + HUD_MS end
end

RegisterCommand('hudonline', function() pressed('tecla') end, false)
RegisterKeyMapping('hudonline', 'Mostrar nivel, dinheiro e eventos', 'keyboard', 'DOWN')

CreateThread(function()
    local up, place, shown, last, readAt, askAt = '', nil, false, 0, 0, 0
    while true do
        local now = GetGameTimer()
        if now >= readAt then
            readAt = now + 100
            up = GetConvar('vimp_client_hud_up', '')
            local corner, area = GetConvar('vimp_client_hud_corner', ''), GetConvar('vimp_client_hud_area', '')
            local money = GetConvar('vimp_client_hud_money', '0') == '1' -- o cliente escondeu o dinheiro do jogo
            local key = (up ~= '' and 'k' or '') .. '|' .. corner .. '|' .. area .. '|' .. tostring(money)
            if key ~= place then
                place = key
                nui({ type = 'place', client = up ~= '', corner = corner, area = area, money = money })
            end
        end
        local want = up == '1'
        if up == '' then
            local ok, hit = pcall(IsControlJustPressed, 0, REVEAL_HUD)
            if ok and hit and hit ~= 0 then pressed('acao do jogo') end
            local read, buttons = pcall(GetGamepadButtons)
            buttons = read and math.tointeger(buttons) or 0
            if buttons & ~last & PAD_DOWN ~= 0 then pressed('controle') end
            last = buttons
            want = now < hudTill and not IsPauseMenuActive()
        end
        if want ~= shown then
            shown = want
            nui({ type = 'hud', show = want })
        end
        if want and now >= askAt then
            askAt = now + 1000
            TriggerEvent('vimp_online:hudAsk') -- vimp-seasonal e vimp-freemode respondem
        end
        Wait(0)
    end
end)

AddEventHandler('vimp_online:hudSeason', function(data)
    nui({ type = 'season', data = data })
end)

AddEventHandler('vimp_online:hudEvent', function(data)
    nui({ type = 'event', data = data })
end)

RegisterNetEvent('vimp_online:rewardToast', function(data)
    if type(data) ~= 'table' then return end
    nui({
        type = 'reward',
        cash = data.cash or 0,
        rp = data.rp or 0,
        reason = data.reason or '',
        tag = data.tag or '',
        levelUp = data.levelUp == true,
        level = data.level or 1,
    })
end)

RegisterNetEvent('vimp_online:spawnGarageCar', function(model, _, plate)
    CreateThread(function()
        local ped = PlayerPedId()
        if ped == 0 or type(CreateVehicle) ~= 'function' then return end
        if lastGarageVeh ~= 0 then
            deleteEntitySafe(lastGarageVeh)
            lastGarageVeh = 0
        end
        local c = GetEntityCoords(ped)
        local h = headingDegOf(ped)
        local rad = math.rad(h)
        local sx = c.x - math.sin(rad) * 4.5
        local sy = c.y + math.cos(rad) * 4.5
        local sz = c.z + 0.6

        local key = FALLBACK_CAR_KEY
        if type(GetModelKey) == 'function' then
            local ok, k = pcall(GetModelKey, model)
            if ok and k and k ~= 0 then key = k end
        end
        RequestCollisionAtCoord(sx, sy, sz)
        local ok, veh = pcall(CreateVehicle, key, sx, sy, sz, h, plate or 'ONLINE')
        if (not ok or not veh or veh == 0) and key ~= FALLBACK_CAR_KEY then
            ok, veh = pcall(CreateVehicle, FALLBACK_CAR_KEY, sx, sy, sz, h, plate or 'ONLINE')
        end
        if ok and veh and veh ~= 0 then
            lastGarageVeh = veh
            if type(SetVehicleOnGroundProperly) == 'function' then pcall(SetVehicleOnGroundProperly, veh) end
            if type(SetVehicleEngineOn) == 'function' then pcall(SetVehicleEngineOn, veh, true, true, false) end
            if type(SetPedIntoVehicle) == 'function' then pcall(SetPedIntoVehicle, ped, veh, -1) end
        end
    end)
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        if lastGarageVeh ~= 0 then
            deleteEntitySafe(lastGarageVeh)
            lastGarageVeh = 0
        end
        nui({ type = 'hide' })
    end
end)
