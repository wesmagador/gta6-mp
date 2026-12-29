-- vimp-seasonal (server): eventos sazonais (Halloween, Festivo/Natal, Independencia, Sao Valentim)
-- com clima real do GTA VI, bonus para vimp-online, colecionaveis no mapa, Slasher no Halloween e /presente diario.

local KVP_MODE = 'vimp_seasonal_mode_v1'
local KVP_DAILY = 'vimp_seasonal_daily_v1'
local KVP_COLL = 'vimp_seasonal_coll_v1'

local themes = {
    halloween = {
        id = 'halloween', name = 'Halloween em Leonida', item = 'Abobora',
        weather = 'am_veryfoggy', effect = 'mist', color = 'COLOR_RED',
        bonus = 1.25, label = 'HALLOWEEN +25%',
    },
    natal = {
        id = 'natal', name = 'Festivo / Fim de Ano', item = 'Presente',
        weather = 'am_highpressure_cool', effect = 'snow', color = 'COLOR_GREEN',
        bonus = 1.25, label = 'FESTIVO +25%',
    },
    independencia = {
        id = 'independencia', name = 'Dia da Independencia', item = 'Caixa Comemorativa',
        weather = 'am_sunny', effect = 'confetti', color = 'COLOR_YELLOW',
        bonus = 1.25, label = 'INDEPENDENCIA +25%',
    },
    valentim = {
        id = 'valentim', name = 'Sao Valentim', item = 'Pacote Especial',
        weather = 'am_highpressure', effect = 'petals', color = 'COLOR_PINK',
        bonus = 1.25, label = 'VALENTIM +25%',
    },
}

local collectibleSpots = {
    { id = 1,  x = -1618.1, y = 398.0,   z = 3.4  },
    { id = 2,  x = -1303.6, y = 819.0,   z = 6.6  },
    { id = 3,  x = -1371.9, y = 786.6,   z = 4.6  },
    { id = 4,  x = -785.2,  y = 487.6,   z = 3.4  },
    { id = 5,  x = -1220.6, y = -125.6,  z = 2.2  },
    { id = 6,  x = -1293.1, y = -395.3,  z = 3.3  },
    { id = 7,  x = -436.6,  y = 1631.9,  z = 4.0  },
    { id = 8,  x = -1390.3, y = 2868.3,  z = 11.2 },
    { id = 9,  x = -2283.9, y = -5936.5, z = 2.9  },
    { id = 10, x = -2245.7, y = -5276.7, z = 3.6  },
}

local mode = 'auto'
local dailyClaims = {}
local collected = {} -- [playerKey] = { [themeId] = { [spotId] = true } }
local activeTheme = nil
local haunted = {} -- [src] = quando o Veiculo Assombrado apareceu

local function tell(src, text)
    if src == 0 then
        print('[sazonal] ' .. tostring(text))
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'sazonal', tostring(text) } })
    end
end

-- Onde o servidor ve o jogador: o que o jogo dele diz ter alcancado so vale se ele estiver la.
-- (A posicao chega um pouco atrasada: a 300 km/h sao uns 40 m.)
local LATE = 45.0
local function near(src, pt, radius)
    local ped = GetPlayerPed(src)
    if not pt or not ped or ped == 0 then return false end
    local c = GetEntityCoords(ped)
    if not c or (c.x == 0.0 and c.y == 0.0) then return false end
    local dx, dy = c.x - pt.x, c.y - pt.y
    return math.sqrt(dx * dx + dy * dy) <= radius + LATE
end

local function broadcast(text)
    print('[sazonal] ' .. tostring(text))
    TriggerClientEvent('chat:addMessage', -1, { args = { 'sazonal', tostring(text) } })
end

local function safeJsonDecode(raw)
    if type(raw) ~= 'string' or raw == '' then return nil end
    if type(json) ~= 'table' or type(json.decode) ~= 'function' then return nil end
    local ok, data = pcall(json.decode, raw)
    if ok and type(data) == 'table' then return data end
    return nil
end

local function safeJsonEncode(val)
    if type(json) ~= 'table' or type(json.encode) ~= 'function' then return nil end
    local ok, raw = pcall(json.encode, val)
    if ok and type(raw) == 'string' then return raw end
    return nil
end

local function loadState()
    if type(GetResourceKvpString) ~= 'function' then return end
    local okM, m = pcall(GetResourceKvpString, KVP_MODE)
    if okM and type(m) == 'string' and m ~= '' then mode = m end
    local okD, d = pcall(GetResourceKvpString, KVP_DAILY)
    if okD then
        local dec = safeJsonDecode(d)
        if type(dec) == 'table' then dailyClaims = dec end
    end
    local okC, c = pcall(GetResourceKvpString, KVP_COLL)
    if okC then
        local dec = safeJsonDecode(c)
        if type(dec) == 'table' then collected = dec end
    end
end

local function saveState()
    if type(SetResourceKvp) ~= 'function' then return end
    pcall(SetResourceKvp, KVP_MODE, tostring(mode))
    local rd = safeJsonEncode(dailyClaims)
    if rd then pcall(SetResourceKvp, KVP_DAILY, rd) end
    local rc = safeJsonEncode(collected)
    if rc then pcall(SetResourceKvp, KVP_COLL, rc) end
end

local function playerKey(src)
    if type(GetPlayerIdentifierByType) == 'function' then
        local ok, lic = pcall(GetPlayerIdentifierByType, src, 'license')
        if ok and type(lic) == 'string' and lic ~= '' then return lic end
    end
    -- Pelo nome, qualquer um poderia gastar ou refazer o que e de outro.
    return nil
end

local function resolveTheme()
    if mode == 'off' then return nil end
    if themes[mode] then return themes[mode] end
    local d = os.date('*t')
    if not d then return nil end
    if d.month == 10 then return themes.halloween end
    if d.month == 12 then return themes.natal end
    if d.month == 7 and d.day >= 1 and d.day <= 10 then return themes.independencia end
    if d.month == 2 and d.day >= 10 and d.day <= 18 then return themes.valentim end
    return nil
end

local function remainingSpotsFor(src)
    if not activeTheme then return {}, 0 end
    local pk = playerKey(src)
    local byTheme = (pk and collected[pk] and collected[pk][activeTheme.id]) or {}
    local list = {}
    local done = 0
    for _, s in ipairs(collectibleSpots) do
        if byTheme[tostring(s.id)] then
            done = done + 1
        else
            list[#list + 1] = s
        end
    end
    return list, done
end

local function syncPlayer(src)
    if not src or src <= 0 or not GetPlayerName(src) then return end
    if not activeTheme then
        TriggerClientEvent('vimp_seasonal:sync', src, { active = false })
        return
    end
    local spotsLeft, done = remainingSpotsFor(src)
    TriggerClientEvent('vimp_seasonal:sync', src, {
        active = true,
        id = activeTheme.id,
        name = activeTheme.name,
        item = activeTheme.item,
        effect = activeTheme.effect,
        color = activeTheme.color,
        spots = spotsLeft,
        done = done,
        total = #collectibleSpots,
    })
end

local function applyTheme(announce)
    activeTheme = resolveTheme()
    if activeTheme then
        pcall(SetConvar, 'vimp_weather', activeTheme.weather)
        TriggerEvent('vimp_online:setSeasonalBonus', activeTheme.bonus, activeTheme.label)
        if announce then
            broadcast(('Evento sazonal ativo: %s! Clima tematico, +25%% GTA$/RP, 10x %s no mapa e /presente diario.'):format(
                activeTheme.name, activeTheme.item))
        end
    else
        pcall(SetConvar, 'vimp_weather', 'am_sunny')
        TriggerEvent('vimp_online:setSeasonalBonus', 1.0, '')
        if announce then
            broadcast('Eventos sazonais desativados (clima padrao restaurado).')
        end
    end
    for _, pid in ipairs(GetPlayers()) do
        syncPlayer(tonumber(pid))
    end
end

-- Encontro periodico de Halloween (Slasher / Veiculo Assombrado)
CreateThread(function()
    while true do
        Wait(240000) -- a cada 4 min se Halloween estiver ativo
        if activeTheme and activeTheme.id == 'halloween' then
            local ids = GetPlayers()
            if #ids > 0 then
                local chosen = tonumber(ids[math.random(1, #ids)])
                if chosen then
                    haunted[chosen] = GetGameTimer()
                    TriggerClientEvent('vimp_seasonal:slasher', chosen)
                    tell(chosen, 'Um Veiculo Assombrado apareceu atras de voce! Sobreviva ou destrua ele!')
                end
            end
        end
    end
end)

RegisterNetEvent('vimp_seasonal:ready', function()
    local src = tonumber(source)
    if src and src > 0 then syncPlayer(src) end
end)

RegisterNetEvent('vimp_seasonal:collect', function(spotId)
    local src = tonumber(source)
    if not activeTheme or not src or src <= 0 then return end
    local id = math.tointeger(tonumber(spotId))
    if not id then return end
    local valid = false
    for _, s in ipairs(collectibleSpots) do
        if s.id == id then valid = near(src, s, 16.0) break end
    end
    if not valid then return end
    local pk = playerKey(src)
    if not pk then return end
    collected[pk] = collected[pk] or {}
    collected[pk][activeTheme.id] = collected[pk][activeTheme.id] or {}
    local key = tostring(id)
    if collected[pk][activeTheme.id][key] then return end
    collected[pk][activeTheme.id][key] = true
    saveState()

    local _, done = remainingSpotsFor(src)
    TriggerEvent('vimp_online:reward', src, 7500, 400, 'seasonal',
        ('%s (%d/%d)'):format(activeTheme.item, done, #collectibleSpots))
    if done == #collectibleSpots then
        TriggerEvent('vimp_online:reward', src, 50000, 3000, 'seasonal',
            ('Colecao completa: %s!'):format(activeTheme.name))
        broadcast(('%s completou todos os 10 colecionaveis de %s!'):format(
            GetPlayerName(src) or ('#' .. src), activeTheme.name))
    end
    syncPlayer(src)
end)

RegisterNetEvent('vimp_seasonal:slasherWin', function()
    local src = tonumber(source)
    if not activeTheme or activeTheme.id ~= 'halloween' then return end
    -- Uma vez por aparicao, e so enquanto ela dura (45 s, e um pouco para carregar).
    local at = haunted[src]
    if not at or GetGameTimer() - at > 75000 then return end
    haunted[src] = nil
    TriggerEvent('vimp_online:reward', src, 20000, 1000, 'seasonal', 'Sobreviveu ao Veiculo Assombrado!')
end)

AddEventHandler('playerDropped', function()
    haunted[tonumber(source) or 0] = nil
end)

RegisterCommand('sazonal', function(src, args)
    local sub = tostring(args[1] or ''):lower()
    if sub == '' then
        if activeTheme then
            local done = 0
            if src > 0 then
                local _
                _, done = remainingSpotsFor(src)
            end
            tell(src, ('Ativo [%s]: %s | Bonus: %s | Colecionaveis: %d/%d'):format(
                mode, activeTheme.name, activeTheme.label, done, #collectibleSpots))
        else
            tell(src, ('Nenhum evento sazonal ativo (modo: %s).'):format(mode))
        end
        tell(src, 'Use: /presente | /neve (liga/desliga efeitos) | Admin: /sazonal <auto|off|halloween|natal|independencia|valentim>')
        return
    end
    local allowed = (src == 0)
    if not allowed and type(IsPlayerAceAllowed) == 'function' then
        local ok, adm = pcall(IsPlayerAceAllowed, src, 'command.sazonal')
        if ok and adm then allowed = true end
    end
    if not allowed then
        return tell(src, 'Apenas admins podem trocar o tema sazonal.')
    end
    if sub == 'auto' or sub == 'off' or themes[sub] then
        mode = sub
        saveState()
        applyTheme(true)
    else
        tell(src, 'Temas: auto, off, halloween, natal, independencia, valentim')
    end
end, false)

RegisterCommand('presente', function(src)
    if src == 0 then return end
    if not activeTheme then
        return tell(src, 'Nenhum evento sazonal ativo para resgatar recompensa diaria.')
    end
    local today = os.date('%Y-%m-%d')
    local pk = playerKey(src)
    if not pk then return tell(src, 'Seu jogo nao mandou a licenca: sem ela nao ha premio diario.') end
    local key = pk .. ':' .. activeTheme.id .. ':' .. today
    if dailyClaims[key] then
        return tell(src, ('Voce ja resgatou seu premio diario de %s hoje!'):format(activeTheme.name))
    end
    dailyClaims[key] = true
    saveState()
    TriggerEvent('vimp_online:reward', src, 30000, 1500, 'seasonal', 'Presente diario: ' .. activeTheme.name)
    tell(src, ('Recompensa diaria de %s resgatada!'):format(activeTheme.name))
end, false)

loadState()
applyTheme(false)
print(('[vimp-seasonal] pronto: modo=%s, ativo=%s'):format(mode, activeTheme and activeTheme.id or 'nenhum'))
