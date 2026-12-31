-- vimp-online (server): economia GTA$, RP/nivel, bonus semanais e de fim de semana,
-- loja de veiculos com descontos rotativos, garagem persistente, ranking e o personagem de cada jogador
-- (posicao, modelo, roupa, armas e vida), que fica aqui e nao tem relacao com o save da historia.

-- Um registro por jogador. O v1 guardava todos num texto so: e lido uma vez e fica como estava.
local KVP_PROFILE = 'perfil:'
local KVP_PROFILES_V1 = 'vimp_online_profiles_v1'
local KVP_MOVED = 'vimp_online_moved_v2'
local SAVE_EVERY_MS = 30000
local MAX_CLOTHES, MAX_WEAPONS = 64, 48
local KVP_WEEK_MODE = 'vimp_online_week_mode_v1'

local START_CASH = 25000
local profiles = {} -- [identifier] = { name, cash, rp, level, garage={}, stats={} }
local idBySrc = {}  -- [src] = identifier
local restored = {} -- [src] = true: o jogo ja tem o personagem; antes disso nada dele e guardado
local dirty = {}    -- [identifier] = true: mudou desde a ultima gravacao

local weekMode = 'auto' -- 'auto', '1'..'4', '2x'
local seasonalMult = 1.0
local seasonalLabel = nil

local weeklyThemes = {
    {
        id = 1,
        name = 'Semana do Modo Livre',
        short = '2x MODO LIVRE',
        mults = { freemode = 2.0 },
        discounts = { emerus = 0.35, tempesta = 0.35, coquette4 = 0.35 },
    },
    {
        id = 2,
        name = 'Semana da Velocidade',
        short = '2x CORRIDAS',
        mults = { race = 2.0, timetrial = 2.0 },
        discounts = { furia = 0.35, thrax = 0.35, zorrusso = 0.35, comet7 = 0.35 },
    },
    {
        id = 3,
        name = 'Semana de Combate e Cargas',
        short = '2x CARGAS/COMBATE',
        mults = { special = 2.0 },
        discounts = { buffalo6 = 0.35, gauntlet4 = 0.35, banshee = 0.35 },
    },
    {
        id = 4,
        name = 'Semana Mega Bonus',
        short = '2x EM TUDO',
        mults = { all = 2.0 },
        discounts = { emerus = 0.40, tempesta = 0.40, furia = 0.40, banshee = 0.40 },
    },
}

local catalog = {
    { id = 1,  model = 'emerus',       name = 'Progen Emerus',         price = 450000, plate = 'EMERUS' },
    { id = 2,  model = 'tempesta',     name = 'Pegassi Tempesta',      price = 390000, plate = 'TEMPST' },
    { id = 3,  model = 'coquette4',    name = 'Invetero Coquette D10', price = 320000, plate = 'COQUTT' },
    { id = 4,  model = 'furia',        name = 'Grotti Furia',          price = 420000, plate = 'FURIA'  },
    { id = 5,  model = 'thrax',        name = 'Truffade Thrax',        price = 440000, plate = 'THRAX'  },
    { id = 6,  model = 'zorrusso',     name = 'Pegassi Zorrusso',      price = 360000, plate = 'ZORRS'  },
    { id = 7,  model = 'banshee',      name = 'Bravado Banshee',       price = 180000, plate = 'BANSH'  },
    { id = 8,  model = 'carbonizzare', name = 'Grotti Carbonizzare',   price = 145000, plate = 'CARBNZ' },
    { id = 9,  model = 'comet7',       name = 'Pfister Comet S2',      price = 210000, plate = 'COMET'  },
    { id = 10, model = 'gauntlet4',    name = 'Bravado Gauntlet',      price = 85000,  plate = 'GAUNT'  },
}

local function tell(src, text)
    if src == 0 then
        print('[online] ' .. tostring(text))
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'online', tostring(text) } })
    end
end

local function broadcast(text)
    print('[online] ' .. tostring(text))
    TriggerClientEvent('chat:addMessage', -1, { args = { 'online', tostring(text) } })
end

local function fmtCash(n)
    local s = tostring(math.floor(tonumber(n) or 0))
    local out = s:reverse():gsub('(%d%d%d)', '%1.'):reverse():gsub('^%.', '')
    return 'GTA$ ' .. out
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

local function loadData()
    if type(GetResourceKvpString) ~= 'function' then return end
    local find = StartFindKvp(KVP_PROFILE)
    while true do
        local key = FindKvp(find)
        if not key then break end
        local p = safeJsonDecode(GetResourceKvpString(key))
        if p then
            profiles[key:sub(#KVP_PROFILE + 1)] = p
        else
            print('[online] AVISO: um perfil guardado nao pode ser lido e ficou como estava.')
        end
    end
    EndFindKvp(find)
    if GetResourceKvpString(KVP_MOVED) ~= '1' then
        local raw = GetResourceKvpString(KVP_PROFILES_V1)
        local old = safeJsonDecode(raw)
        local moved, named = 0, 0
        for id, p in pairs(old or {}) do
            -- (Um perfil so pelo nome seria de quem usasse aquele nome.)
            if type(p) ~= 'table' or not tostring(id):find('^license') then
                named = named + 1
            elseif not profiles[id] then
                profiles[id] = p
                local text = safeJsonEncode(p)
                if text then SetResourceKvp(KVP_PROFILE .. id, text) end
                moved = moved + 1
            end
        end
        -- (Um v1 que nao se le fica para outra vez.)
        if old or not raw or raw == '' then SetResourceKvp(KVP_MOVED, '1') end
        print(('[online] %d perfil(is) passados para um registro cada, %d sem licenca deixados no antigo.'):format(moved, named))
    end
    local okW, rawW = pcall(GetResourceKvpString, KVP_WEEK_MODE)
    if okW and type(rawW) == 'string' and rawW ~= '' then
        weekMode = rawW
    end
end

local function saveProfile(id)
    local p = id and profiles[id]
    if not p or p.guest then return end
    local raw = safeJsonEncode(p)
    if raw and pcall(SetResourceKvp, KVP_PROFILE .. id, raw) then dirty[id] = nil end
end

local function saveWeekMode()
    if type(SetResourceKvp) ~= 'function' then return end
    pcall(SetResourceKvp, KVP_WEEK_MODE, tostring(weekMode))
end

local function xpForNext(level)
    level = math.max(1, math.floor(tonumber(level) or 1))
    return 800 + (level - 1) * 450
end

local function playerIdentifier(src)
    if idBySrc[src] then return idBySrc[src] end
    local id = nil
    if type(GetPlayerIdentifierByType) == 'function' then
        local ok, lic = pcall(GetPlayerIdentifierByType, src, 'license')
        if ok and type(lic) == 'string' and lic ~= '' then id = lic end
    end
    -- Sem licenca o perfil vale so ate sair: pelo nome, qualquer um poderia usar o de outro.
    if not id then return 'guest:' .. tostring(src) end
    idBySrc[src] = id
    return id
end

local function ensureProfile(src)
    local id = playerIdentifier(src)
    local name = GetPlayerName(src) or ('Jogador ' .. tostring(src))
    local p = profiles[id]
    if not p then
        p = {
            name = name,
            cash = START_CASH,
            rp = 0,
            level = 1,
            garage = {},
            stats = { races = 0, events = 0, timetrials = 0, collectibles = 0 },
        }
        if id:find('^guest:') then p.guest = true end
        profiles[id] = p
        saveProfile(id)
    else
        p.name = name
        if type(p.garage) ~= 'table' then p.garage = {} end
        if type(p.stats) ~= 'table' then p.stats = { races = 0, events = 0, timetrials = 0, collectibles = 0 } end
        p.cash = math.floor(tonumber(p.cash) or START_CASH)
        p.rp = math.floor(tonumber(p.rp) or 0)
        p.level = math.max(1, math.floor(tonumber(p.level) or 1))
    end
    return p, id
end

local function isWeekend()
    local d = os.date('*t')
    return d and (d.wday == 1 or d.wday == 7)
end

local function currentWeek()
    if weekMode == '2x' then
        return weeklyThemes[4]
    end
    local idx = math.tointeger(tonumber(weekMode))
    if idx and idx >= 1 and idx <= #weeklyThemes then
        return weeklyThemes[idx]
    end
    local wk = tonumber(os.date('%W')) or 0
    return weeklyThemes[(wk % #weeklyThemes) + 1]
end

local function totalMultiplier(category)
    local wk = currentWeek()
    local mult = 1.0
    local tags = {}
    local cat = tostring(category or 'freemode'):lower()
    local wkMult = (wk.mults and (wk.mults.all or wk.mults[cat])) or 1.0
    if wkMult > 1.0 then
        mult = mult * wkMult
        tags[#tags + 1] = wk.short
    end
    if isWeekend() then
        mult = mult * 1.5
        tags[#tags + 1] = 'FDS +50%'
    end
    if seasonalMult and seasonalMult > 1.0 then
        mult = mult * seasonalMult
        tags[#tags + 1] = seasonalLabel or 'SAZONAL'
    end
    return mult, tags
end

local function discountedPrice(car)
    local wk = currentWeek()
    local disc = (wk.discounts and wk.discounts[car.model]) or 0.0
    local final = math.floor(car.price * (1.0 - disc) + 0.5)
    return final, disc
end

local function syncProfile(src)
    if not src or src <= 0 or not GetPlayerName(src) then return end
    local p = ensureProfile(src)
    local wk = currentWeek()
    local badge = wk.short
    if isWeekend() then badge = badge .. ' · FDS' end
    if seasonalMult > 1.0 and seasonalLabel then badge = badge .. ' · ' .. seasonalLabel end
    TriggerClientEvent('vimp_online:profile', src, {
        name = p.name,
        cash = p.cash,
        rp = p.rp,
        level = p.level,
        nextRp = xpForNext(p.level),
        weekName = wk.name,
        bonusBadge = badge,
    })
end

local function syncAll()
    for _, pid in ipairs(GetPlayers()) do
        syncProfile(tonumber(pid))
    end
end

local function addReward(src, baseCash, baseRp, category, reason)
    src = math.tointeger(tonumber(src))
    if not src or src <= 0 or not GetPlayerName(src) then return 0, 0 end
    local p, id = ensureProfile(src)
    local mult, tags = totalMultiplier(category)
    local cash = math.max(0, math.floor((tonumber(baseCash) or 0) * mult + 0.5))
    local rp = math.max(0, math.floor((tonumber(baseRp) or 0) * mult + 0.5))
    p.cash = p.cash + cash
    p.rp = p.rp + rp

    local cat = tostring(category or '')
    if cat == 'race' then p.stats.races = (p.stats.races or 0) + 1
    elseif cat == 'timetrial' then p.stats.timetrials = (p.stats.timetrials or 0) + 1
    elseif cat == 'seasonal' then p.stats.collectibles = (p.stats.collectibles or 0) + 1
    else p.stats.events = (p.stats.events or 0) + 1
    end

    local leveledUp = false
    while p.rp >= xpForNext(p.level) do
        p.rp = p.rp - xpForNext(p.level)
        p.level = p.level + 1
        leveledUp = true
    end
    saveProfile(id)
    syncProfile(src)

    local tagStr = (#tags > 0) and table.concat(tags, ' · ') or ''
    TriggerClientEvent('vimp_online:rewardToast', src, {
        cash = cash,
        rp = rp,
        reason = tostring(reason or 'Recompensa'),
        tag = tagStr,
        levelUp = leveledUp,
        level = p.level,
    })
    if leveledUp then
        broadcast(('%s subiu para o Nivel %d!'):format(p.name, p.level))
    end
    return cash, rp
end

-- API entre resources (eventos + exports)
AddEventHandler('vimp_online:reward', function(src, baseCash, baseRp, category, reason)
    addReward(src, baseCash, baseRp, category, reason)
end)

AddEventHandler('vimp_online:setSeasonalBonus', function(mult, label)
    seasonalMult = tonumber(mult) or 1.0
    seasonalLabel = (label and label ~= '') and tostring(label) or nil
    syncAll()
end)

AddEventHandler('vimp_online:reqMeta', function(src)
    src = math.tointeger(tonumber(src))
    if not src or src <= 0 or not GetPlayerName(src) then return end
    local p = ensureProfile(src)
    local store = {}
    for _, c in ipairs(catalog) do
        local final, disc = discountedPrice(c)
        local lbl = c.name .. ' (' .. fmtCash(final) .. (disc > 0 and (' -' .. math.floor(disc * 100) .. '%') or '') .. ')'
        store[#store + 1] = { id = c.id, label = lbl, cmd = 'comprar ' .. tostring(c.id) }
    end
    local garage = {}
    for i, g in ipairs(p.garage or {}) do
        garage[#garage + 1] = { id = i, label = tostring(g.name or ('Carro ' .. i)), cmd = 'carro ' .. tostring(i) }
    end
    TriggerEvent('vimp_menu:metaReply', src, { store = store, garage = garage, players = #GetPlayers() })
end)

if type(exports) == 'table' or type(exports) == 'function' then
    pcall(exports, 'AddReward', addReward)
end

-- O personagem que o jogador criou (vimp-criador): modelo, rosto e medidas so mudam por la.
local function criadoDe(char)
    return type(char) == 'table' and type(char.criado) == 'table' and char.criado or nil
end

-- `inteiro`: o rosto pode nao ser mais o dele, mesmo com o modelo certo (desistiu de mudar).
local function devolve(src, inteiro)
    local p = ensureProfile(src)
    local char = type(p.char) == 'table' and p.char or false
    TriggerClientEvent('vimp_online:character', src, char, inteiro == true)
    local criado = criadoDe(char)
    if criado then TriggerEvent('vimp_criador:tem', src, criado) end
end

-- Quem ainda nao criou o seu cria antes de jogar, tambem quem ja jogava aqui.
local function entra(src)
    if not criadoDe(ensureProfile(src).char) and GetResourceState('vimp-criador') == 'started' then
        TriggerEvent('vimp_criador:comecar', src)
    else
        devolve(src)
    end
end

-- Do vimp-criador, que ja conferiu a escolha.
AddEventHandler('vimp_online:criado', function(src, criado, pecas, mudou)
    if not GetPlayerName(src) then return end
    local p, id = ensureProfile(src)
    if type(p.char) ~= 'table' then p.char = {} end
    if criadoDe(p.char) and not mudou then return devolve(src) end
    p.char.criado, p.char.model, p.char.clothes = criado, criado.modelo, pecas
    saveProfile(id)
    if p.guest then tell(src, 'Sem conta de licenca, este personagem vale so ate voce sair.') end
    devolve(src)
end)

-- A criacao nao abriu: joga como esta, e ela volta na proxima entrada.
AddEventHandler('vimp_online:semCriacao', function(src)
    if GetPlayerName(src) then devolve(src, true) end
end)

-- O vimp-criador reiniciou com este jogador ja no mundo.
AddEventHandler('vimp_online:quem', function(src)
    if not restored[src] or not GetPlayerName(src) then return end
    local criado = criadoDe(ensureProfile(src).char)
    if criado then TriggerEvent('vimp_criador:tem', src, criado) end
    TriggerClientEvent('vimp_criador:chegou', src)
end)

-- Um admin mandou refazer.
AddEventHandler('vimp_online:refazer', function(src)
    if not GetPlayerName(src) then return end
    local p, id = ensureProfile(src)
    restored[src] = nil
    if type(p.char) == 'table' then p.char.criado, p.char.model, p.char.clothes = nil, nil, nil end
    saveProfile(id)
    TriggerClientEvent('vimp_online:solta', src)
    entra(src)
end)

-- Cliente pronto
RegisterNetEvent('vimp_online:ready', function()
    local src = tonumber(source)
    if src and src > 0 then
        restored[src] = nil
        syncProfile(src)
        entra(src)
    end
end)

-- O personagem ---------------------------------------------------------------------------------------------------

local function charOf(src)
    local p, id = ensureProfile(src)
    if type(p.char) ~= 'table' then p.char = {} end
    return p.char, id
end

local function sound(v, limit)
    v = tonumber(v)
    return v and v == v and math.abs(v) <= limit
end

-- Onde esta e como esta: e o que o servidor mesmo sabe do jogador.
local function sample(src)
    if not restored[src] or not GetPlayerName(src) then return end
    local ped = GetPlayerPed(src)
    if not ped or ped == 0 then return end
    local health = math.floor(tonumber(GetEntityHealth(ped)) or 0)
    -- (Morto: volta como estava antes.)
    if health <= 0 then return end
    local c = GetEntityCoords(ped)
    if not c or (c.x == 0.0 and c.y == 0.0) or not (sound(c.x, 50000) and sound(c.y, 50000) and sound(c.z, 5000)) then return end
    local char, id = charOf(src)
    local h = math.deg(tonumber(GetEntityHeading(ped)) or 0.0) % 360
    local tenth = function(v) return math.floor(v * 10 + 0.5) / 10 end
    char.x, char.y, char.z, char.h, char.health = tenth(c.x), tenth(c.y), tenth(c.z), tenth(h), health
    local model = GetEntityModel(ped)
    if model and model ~= 0 and not criadoDe(char) then char.model = ('0x%016X'):format(model) end
    dirty[id] = true
end

-- O jogo do jogador ja o pos como estava (ou e novo aqui): dai em diante o que muda e guardado.
RegisterNetEvent('vimp_online:restored', function()
    local src = tonumber(source)
    if src and src > 0 then restored[src] = true end
end)

-- Vai mudar o personagem (vimp-criador): fica guardado como esta, e nada do que ele experimentar vale ate salvar.
AddEventHandler('vimp_online:mudando', function(src)
    sample(src)
    saveProfile(idBySrc[src])
    restored[src] = nil
    TriggerClientEvent('vimp_online:solta', src)
end)

local function hashes(list, most, read)
    if type(list) ~= 'table' or #list > most then return nil end
    local out = {}
    for i = 1, #list do
        local v = read(list[i])
        if not v then return nil end
        out[i] = v
    end
    return out
end

local function hash(v)
    v = math.tointeger(tonumber(v))
    return v and v >= 0 and v <= 0xFFFFFFFF and v or nil
end

-- Roupa e armas so o jogo do jogador conhece.
RegisterNetEvent('vimp_online:look', function(clothes, weapons)
    local src = tonumber(source)
    if not src or not restored[src] then return end
    local char, id = charOf(src)
    local wears = hashes(clothes, MAX_CLOTHES, function(piece)
        if type(piece) ~= 'table' then return nil end
        local item, variant = hash(piece[1]), hash(piece[2])
        return item and item ~= 0 and variant and { item, variant, hash(piece[3]) } or nil
    end)
    -- O rosto e o que ele criou, seja o que for que o jogo dele diga.
    local criado = criadoDe(char)
    if wears and #wears > 0 and criado and type(criado.fixas) == 'table' and #criado.fixas > 0 then
        local minha, todas = {}, {}
        for _, f in ipairs(criado.fixas) do
            minha[f[3]] = true
            todas[#todas + 1] = f
        end
        for _, piece in ipairs(wears) do
            if not minha[piece[3]] and #todas < MAX_CLOTHES then todas[#todas + 1] = piece end
        end
        wears = todas
    end
    local carries = hashes(weapons, MAX_WEAPONS, function(w) w = hash(w) return w ~= 0 and w or nil end)
    if wears and #wears > 0 then char.clothes = wears end
    if carries then char.weapons = carries end
    dirty[id] = true
end)

CreateThread(function()
    local saved = GetGameTimer()
    while true do
        Wait(5000)
        for _, pid in ipairs(GetPlayers()) do sample(tonumber(pid)) end
        if GetGameTimer() - saved >= SAVE_EVERY_MS then
            saved = GetGameTimer()
            for id in pairs(dirty) do saveProfile(id) end
        end
    end
end)

AddEventHandler('playerDropped', function()
    local src = tonumber(source) or 0
    sample(src)
    saveProfile(idBySrc[src])
    profiles['guest:' .. src] = nil
    dirty['guest:' .. src] = nil
    idBySrc[src], restored[src] = nil, nil
end)

AddEventHandler('onResourceStop', function(name)
    if name ~= GetCurrentResourceName() then return end
    for _, pid in ipairs(GetPlayers()) do sample(tonumber(pid)) end
    for id in pairs(dirty) do saveProfile(id) end
end)

-- Comandos
RegisterCommand('online', function(src)
    tell(src, '=== GTA Online (VI:MP) ===')
    tell(src, '  /perfil              - seu saldo, nivel, RP e estatisticas')
    tell(src, '  /semana [1-4|auto|2x]- bonus semanal e fim de semana')
    tell(src, '  /loja | /comprar <n> - loja de carros com descontos da semana')
    tell(src, '  /garagem | /carro <n>- seus veiculos comprados')
    tell(src, '  /pagar <id> <valor>  - transferir GTA$ para outro jogador')
    tell(src, '  /ranking             - top jogadores (nivel / GTA$)')
    tell(src, '  Outros: /eventos | /timetrial | /corrida | /sazonal | /presente')
end, false)

RegisterCommand('perfil', function(src)
    if src == 0 then return tell(0, 'Use no jogo.') end
    local p = ensureProfile(src)
    local wk = currentWeek()
    tell(src, ('%s | Nivel %d (%d/%d RP) | %s'):format(p.name, p.level, p.rp, xpForNext(p.level), fmtCash(p.cash)))
    tell(src, ('Corridas: %d | Eventos: %d | Contra-relogio: %d | Colecionaveis: %d'):format(
        p.stats.races or 0, p.stats.events or 0, p.stats.timetrials or 0, p.stats.collectibles or 0))
    tell(src, ('Ativo: %s (%s)%s'):format(wk.name, wk.short, isWeekend() and ' + Fim de Semana +50%' or ''))
end, false)

RegisterCommand('semana', function(src, args)
    local sub = tostring(args[1] or ''):lower()
    if sub == '' then
        local wk = currentWeek()
        tell(src, ('Semana ativa [%s]: %s (%s)%s'):format(
            weekMode, wk.name, wk.short, isWeekend() and ' | Fim de Semana +50%!' or ''))
        if seasonalMult > 1.0 and seasonalLabel then
            tell(src, ('Bonus sazonal ativo: %s (%.2fx)'):format(seasonalLabel, seasonalMult))
        end
        local dList = {}
        for _, car in ipairs(catalog) do
            local final, disc = discountedPrice(car)
            if disc > 0 then
                dList[#dList + 1] = ('%s -%d%% (%s)'):format(car.name, math.floor(disc * 100), fmtCash(final))
            end
        end
        if #dList > 0 then
            tell(src, 'Descontos: ' .. table.concat(dList, ' | '))
        end
        return
    end
    local allowed = (src == 0)
    if not allowed and type(IsPlayerAceAllowed) == 'function' then
        local ok, adm = pcall(IsPlayerAceAllowed, src, 'command.semana')
        if ok and adm then allowed = true end
    end
    if not allowed then
        return tell(src, 'Apenas admins podem trocar a rotacao semanal (/semana 1-4|auto|2x).')
    end
    if sub == 'auto' or sub == '2x' or (math.tointeger(tonumber(sub)) and tonumber(sub) >= 1 and tonumber(sub) <= 4) then
        weekMode = sub
        saveWeekMode()
        syncAll()
        local wk = currentWeek()
        broadcast(('Bonus semanal atualizado: %s (%s)!'):format(wk.name, wk.short))
    else
        tell(src, 'Uso: /semana [1|2|3|4|auto|2x]')
    end
end, false)

RegisterCommand('loja', function(src)
    tell(src, '=== Concessionaria (use /comprar <numero>) ===')
    for _, car in ipairs(catalog) do
        local final, disc = discountedPrice(car)
        local dTag = (disc > 0) and (' [-' .. math.floor(disc * 100) .. '% SEMANA]') or ''
        tell(src, ('  %d) %s - %s%s'):format(car.id, car.name, fmtCash(final), dTag))
    end
end, false)

RegisterCommand('comprar', function(src, args)
    if src == 0 then return end
    local id = math.tointeger(tonumber(args[1]))
    local car = nil
    for _, c in ipairs(catalog) do
        if c.id == id then car = c break end
    end
    if not car then return tell(src, 'Uso: /comprar <1-10>  (veja /loja)') end
    local p, profileId = ensureProfile(src)
    for _, owned in ipairs(p.garage) do
        if owned.model == car.model then
            return tell(src, ('Voce ja possui o %s! Use /garagem para retirar.'):format(car.name))
        end
    end
    local price, disc = discountedPrice(car)
    if p.cash < price then
        return tell(src, ('Saldo insuficiente! Precisa de %s (voce tem %s).'):format(fmtCash(price), fmtCash(p.cash)))
    end
    p.cash = p.cash - price
    p.garage[#p.garage + 1] = { model = car.model, name = car.name, plate = car.plate }
    saveProfile(profileId)
    syncProfile(src)
    local dNote = (disc > 0) and (' com ' .. math.floor(disc * 100) .. '% de desconto') or ''
    tell(src, ('Comprado: %s por %s%s! Retire com /carro %d.'):format(car.name, fmtCash(price), dNote, #p.garage))
end, false)

RegisterCommand('garagem', function(src)
    if src == 0 then return end
    local p = ensureProfile(src)
    if #p.garage == 0 then
        return tell(src, 'Sua garagem esta vazia. Veja carros com /loja.')
    end
    tell(src, ('Sua garagem (%d carro(s)) - use /carro <numero>:'):format(#p.garage))
    for i, c in ipairs(p.garage) do
        tell(src, ('  %d) %s'):format(i, c.name))
    end
end, false)

RegisterCommand('carro', function(src, args)
    if src == 0 then return end
    local p = ensureProfile(src)
    if #p.garage == 0 then
        return tell(src, 'Garagem vazia. Compre um carro em /loja.')
    end
    local idx = math.tointeger(tonumber(args[1])) or 1
    local car = p.garage[idx]
    if not car then return tell(src, 'Numero invalido. Veja /garagem.') end
    TriggerClientEvent('vimp_online:spawnGarageCar', src, car.model, car.name, car.plate or 'ONLINE')
    tell(src, ('Entregando seu %s...'):format(car.name))
end, false)

RegisterCommand('pagar', function(src, args)
    if src == 0 then return end
    local target = math.tointeger(tonumber(args[1]))
    local amount = math.floor(tonumber(args[2]) or 0)
    if not target or amount <= 0 or target == src or not GetPlayerName(target) then
        return tell(src, 'Uso: /pagar <id_do_jogador> <valor>')
    end
    local sender, senderId = ensureProfile(src)
    if sender.cash < amount then
        return tell(src, ('Saldo insuficiente (%s).'):format(fmtCash(sender.cash)))
    end
    local recv, recvId = ensureProfile(target)
    if senderId == recvId then return tell(src, 'Os dois usam o mesmo personagem.') end
    sender.cash = sender.cash - amount
    recv.cash = recv.cash + amount
    saveProfile(senderId)
    saveProfile(recvId)
    syncProfile(src)
    syncProfile(target)
    tell(src, ('Voce enviou %s para %s.'):format(fmtCash(amount), recv.name))
    tell(target, ('%s te enviou %s!'):format(sender.name, fmtCash(amount)))
end, false)

RegisterCommand('ranking', function(src)
    local list = {}
    for _, p in pairs(profiles) do
        if type(p) == 'table' then list[#list + 1] = p end
    end
    table.sort(list, function(a, b)
        if (a.level or 1) ~= (b.level or 1) then return (a.level or 1) > (b.level or 1) end
        return (a.cash or 0) > (b.cash or 0)
    end)
    tell(src, '=== Ranking GTA Online ===')
    for i = 1, math.min(5, #list) do
        local p = list[i]
        tell(src, ('  %do %s - Nivel %d | %s'):format(i, p.name or '?', p.level or 1, fmtCash(p.cash or 0)))
    end
end, false)

loadData()
local wk = currentWeek()
print(('[vimp-online] pronto: %s (%s)%s'):format(wk.name, wk.short, isWeekend() and ' + Fim de Semana' or ''))
