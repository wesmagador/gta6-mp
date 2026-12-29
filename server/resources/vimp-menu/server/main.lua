-- vimp-menu (server): executa comandos escolhidos no Menu de Interacao (B) como o proprio jogador
-- mantendo permissoes ACE e envia metadados ao vivo (garagem e precos com desconto semanal).

local ALLOWED = {
    evento = true, eventos = true, timetrial = true, tt = true,
    corrida = true, entrar = true, iniciar = true, sair = true, parar = true,
    sazonal = true, presente = true, perfil = true, semana = true, ranking = true,
    loja = true, comprar = true, garagem = true, carro = true,
    pvp = true, passive = true, team = true, tpamigo = true, hora = true, online = true,
}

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
