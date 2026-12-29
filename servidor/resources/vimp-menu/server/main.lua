-- vimp-menu (server): executa comandos escolhidos no Menu de Interacao (B) como o proprio jogador
-- mantendo permissoes ACE e envia metadados ao vivo (garagem e precos com desconto semanal).

local ALLOWED = {
    evento = true, eventos = true, timetrial = true, tt = true,
    corrida = true, entrar = true, iniciar = true, sair = true, parar = true,
    sazonal = true, presente = true, perfil = true, semana = true, ranking = true,
    loja = true, comprar = true, garagem = true, carro = true,
    pvp = true, passive = true, team = true, tpamigo = true, hora = true, online = true,
}

local CATALOG = {
    { id = 1,  model = 'emerus',       name = 'Progen Emerus',         price = 450000 },
    { id = 2,  model = 'tempesta',     name = 'Pegassi Tempesta',      price = 390000 },
    { id = 3,  model = 'coquette4',    name = 'Invetero Coquette D10', price = 320000 },
    { id = 4,  model = 'furia',        name = 'Grotti Furia',          price = 420000 },
    { id = 5,  model = 'thrax',        name = 'Truffade Thrax',        price = 440000 },
    { id = 6,  model = 'zorrusso',     name = 'Pegassi Zorrusso',      price = 360000 },
    { id = 7,  model = 'banshee',      name = 'Bravado Banshee',       price = 180000 },
    { id = 8,  model = 'carbonizzare', name = 'Grotti Carbonizzare',   price = 145000 },
    { id = 9,  model = 'comet7',       name = 'Pfister Comet S2',      price = 210000 },
    { id = 10, model = 'gauntlet4',    name = 'Bravado Gauntlet',      price = 85000  },
}

local WEEK_DISCOUNTS = {
    [1] = { emerus = 0.35, tempesta = 0.35, coquette4 = 0.35 },
    [2] = { furia = 0.35, thrax = 0.35, zorrusso = 0.35, comet7 = 0.35 },
    [3] = { buffalo6 = 0.35, gauntlet4 = 0.35, banshee = 0.35 },
    [4] = { emerus = 0.40, tempesta = 0.40, furia = 0.40, banshee = 0.40 },
}

local function fmtCash(n)
    local s = tostring(math.floor(tonumber(n) or 0))
    return 'GTA$ ' .. s:reverse():gsub('(%d%d%d)', '%1.'):reverse():gsub('^%.', '')
end

local function safeDecode(raw)
    if type(raw) ~= 'string' or raw == '' or type(json) ~= 'table' or type(json.decode) ~= 'function' then return nil end
    local ok, d = pcall(json.decode, raw)
    return (ok and type(d) == 'table') and d or nil
end

local function playerKey(src)
    if type(GetPlayerIdentifierByType) == 'function' then
        local ok, lic = pcall(GetPlayerIdentifierByType, src, 'license')
        if ok and type(lic) == 'string' and lic ~= '' then return lic end
    end
    return 'name:' .. (GetPlayerName(src) or tostring(src)):lower()
end

local function currentWeekIdx()
    local wm = 'auto'
    if type(GetResourceKvpString) == 'function' then
        local ok, raw = pcall(GetResourceKvpString, 'vimp_online_week_mode_v1')
        if ok and type(raw) == 'string' and raw ~= '' then wm = raw end
    end
    if wm == '2x' then return 4 end
    local n = math.tointeger(tonumber(wm))
    if n and n >= 1 and n <= 4 then return n end
    return ((tonumber(os.date('%W')) or 0) % 4) + 1
end

RegisterNetEvent('vimp_menu:exec', function(line)
    local src = tonumber(source)
    if not src or src <= 0 or type(line) ~= 'string' then return end
    line = line:match('^%s*(.-)%s*$') or ''
    if line == '' or #line > 120 then return end
    line = line:gsub('^/', '')
    local cmd = line:match('^(%S+)')
    if not cmd or not ALLOWED[cmd:lower()] then return end
    if type(ExecutePlayerCommand) == 'function' then
        pcall(ExecutePlayerCommand, src, line)
    end
end)

AddEventHandler('vimp_menu:metaReply', function(src, payload)
    src = math.tointeger(tonumber(src))
    if src and src > 0 and type(payload) == 'table' then
        TriggerClientEvent('vimp_menu:meta', src, payload)
    end
end)

RegisterNetEvent('vimp_menu:reqMeta', function()
    local src = tonumber(source)
    if not src or src <= 0 then return end
    TriggerEvent('vimp_online:reqMeta', src)
end)

print('[vimp-menu] pronto: Menu de Interacao (tecla B).')
