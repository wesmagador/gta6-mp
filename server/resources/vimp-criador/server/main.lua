-- vimp-criador (server): quem ainda nao tem personagem cria um antes de jogar. Aqui a escolha e conferida; quem guarda e o vimp-online,
-- junto com o perfil. Depois de criado, muda-se no ponto do mapa (Ponto), que um admin poe onde estiver com /pontopersonagem; e um admin
-- pode mandar alguem criar do zero (/refazerpersonagem <id>).

local SOZINHO = 5000 -- cada um cria numa dimensao so dele: SOZINHO + id
local MAX_PECAS, MAX_REFS = 64, 4096

-- O que faz a pessoa (cabeca, olhos, dentes, cilios, sobrancelha, pele): nao muda com a roupa. As categorias do jogo.
local IDENTIDADE = {}
for _, nome in ipairs({ 'heads', 'eyes', 'teeth', 'eyelashes', 'eyecaps', 'brows', 'browscolor', 'lashes', 'lashescolor', 'skintone' }) do
    for _, antes in ipairs({ '', 'alt', 'proxy' }) do IDENTIDADE[GetHashKey(antes .. nome) & 0xFFFFFFFF] = true end
end

local PERTO = 6.0 -- m do ponto do mapa, pelo que o servidor sabe do jogador
local KVP_PONTO = 'ponto'

local criando = {} -- [src] = 'novo', ou 'muda': tem o seu e veio mudar
local donos = {}   -- [src] = o personagem criado dele
local ponto = Ponto
do
    local x, y, z = tostring(GetResourceKvpString(KVP_PONTO) or ''):match('^(%S+) (%S+) (%S+)$')
    if tonumber(x) and tonumber(y) and tonumber(z) then ponto = { x = tonumber(x), y = tonumber(y), z = tonumber(z) } end
end
local corpos = {}  -- [src] = { altura =, peso =, ... }

local function comeca(src, criado)
    if not GetPlayerName(src) then return end
    criando[src] = criado and 'muda' or 'novo'
    SetPlayerRoutingBucket(src, SOZINHO + src)
    TriggerClientEvent('vimp_criador:abrir', src, criado or false)
end

local function termina(src)
    criando[src] = nil
    if GetPlayerName(src) then SetPlayerRoutingBucket(src, 0) end
end

local function mostraCorpo(src, corpo)
    corpos[src] = corpo
    TriggerClientEvent('vimp_criador:corpo', -1, src, corpo or false)
end

-- Do vimp-online: este jogador entrou sem personagem.
AddEventHandler('vimp_criador:comecar', function(src) comeca(src) end)

-- Do vimp-online: este jogador entrou com o personagem dele.
AddEventHandler('vimp_criador:tem', function(src, criado)
    donos[src] = criado
    local corpo = LerMedidas(type(criado) == 'table' and criado.corpo, criado.sexo)
    if corpo then mostraCorpo(src, corpo) end
end)

-- O jogo dele carregou este resource (talvez depois do pedido para abrir).
RegisterNetEvent('vimp_criador:pronto', function()
    local src = tonumber(source)
    if not src or src <= 0 then return end
    for de, corpo in pairs(corpos) do TriggerClientEvent('vimp_criador:corpo', src, de, corpo) end
    TriggerClientEvent('vimp_criador:ponto', src, ponto)
    if criando[src] then
        TriggerClientEvent('vimp_criador:abrir', src, criando[src] == 'muda' and donos[src] or false)
    elseif GetResourceState('vimp-online') ~= 'started' then
        TriggerClientEvent('vimp_criador:chegou', src)
    else
        -- (Quem ja jogava quando so este resource reiniciou: o vimp-online diz se tem personagem.)
        TriggerEvent('vimp_online:quem', src)
    end
end)

-- No circulo do mapa, quem ja tem o seu pede para mudar.
RegisterNetEvent('vimp_criador:mudar', function()
    local src = tonumber(source)
    if not src or criando[src] or not donos[src] or not GetPlayerName(src) then return end
    local ped = GetPlayerPed(src)
    local c = ped and ped ~= 0 and GetEntityCoords(ped)
    if not c or math.sqrt((c.x - ponto.x) ^ 2 + (c.y - ponto.y) ^ 2) > PERTO or math.abs(c.z - ponto.z) > PERTO then return end
    if (tonumber(GetEntityHealth(ped)) or 0) <= 0 then return end
    print(('[criador] %s veio mudar o personagem'):format(tostring(GetPlayerName(src))))
    -- (O vimp-online guarda onde e como ele esta, e para de ler o corpo dele ate acabar.)
    TriggerEvent('vimp_online:mudando', src)
    comeca(src, donos[src])
end)

local function u32(v)
    v = math.tointeger(tonumber(v))
    return v and v >= 0 and v <= 0xFFFFFFFF and v or nil
end

local function lePecas(lista)
    if type(lista) ~= 'table' or #lista == 0 or #lista > MAX_PECAS then return nil end
    local pecas, fixas = {}, {}
    for i = 1, #lista do
        local p = lista[i]
        if type(p) ~= 'table' then return nil end
        local item, variante, categoria = u32(p[1]), u32(p[2]), u32(p[3])
        if not item or item == 0 or not variante or not categoria then return nil end
        pecas[#pecas + 1] = { item, variante, categoria }
        if IDENTIDADE[categoria] then fixas[#fixas + 1] = pecas[#pecas] end
    end
    return pecas, fixas
end

RegisterNetEvent('vimp_criador:criar', function(dado)
    local src = tonumber(source)
    if not src or not criando[src] then return end
    local function recusa(motivo)
        print(('[criador] personagem de %s recusado: %s'):format(tostring(GetPlayerName(src)), motivo))
        TriggerClientEvent('vimp_criador:resposta', src, false, 'O servidor não aceitou o personagem. Tente de novo.')
    end
    if type(dado) ~= 'table' or not Rostos[dado.sexo] then return recusa('sexo') end
    local rosto = Rostos[dado.sexo][math.tointeger(tonumber(dado.rosto)) or 0]
    if not rosto then return recusa('rosto') end
    local corpo = LerMedidas(dado.corpo, dado.sexo)
    if not corpo then return recusa('corpo') end
    local pecas, fixas = lePecas(dado.pecas)
    if not pecas then return recusa('roupa') end
    local refs = dado.refs
    if refs ~= nil and (type(refs) ~= 'string' or #refs > MAX_REFS or refs:find('[^%g ]')) then refs = nil end
    local criado = {
        v = 1, em = os.time(), sexo = dado.sexo, rosto = math.tointeger(tonumber(dado.rosto)), modelo = rosto[3], refs = refs,
        corpo = corpo, fixas = fixas,
    }
    local mudou = criando[src] == 'muda'
    termina(src)
    donos[src] = criado
    mostraCorpo(src, corpo)
    TriggerClientEvent('vimp_criador:resposta', src, true)
    -- (Daqui o vimp-online guarda e devolve o jogador ao mundo.)
    TriggerEvent('vimp_online:criado', src, criado, pecas, mudou)
    print(('[criador] %s %s o personagem (%s, rosto %d)'):format(tostring(GetPlayerName(src)), mudou and 'mudou' or 'criou', criado.sexo, criado.rosto))
end)

-- O jogo dele nao conseguiu mostrar a criacao: joga como esta, e ela volta na proxima entrada.
RegisterNetEvent('vimp_criador:falhou', function(motivo)
    local src = tonumber(source)
    if not src or not criando[src] then return end
    print(('[criador] a criacao nao abriu para %s: %s'):format(tostring(GetPlayerName(src)), tostring(motivo):sub(1, 120):gsub('%c', ' ')))
    termina(src)
    TriggerEvent('vimp_online:semCriacao', src)
end)

RegisterNetEvent('vimp_criador:sair', function()
    local src = tonumber(source)
    if not src or not criando[src] then return end
    if criando[src] == 'muda' then
        -- Desistiu: volta com o que tinha.
        termina(src)
        TriggerClientEvent('vimp_criador:resposta', src, true)
        return TriggerEvent('vimp_online:semCriacao', src)
    end
    DropPlayer(src, 'Você saiu antes de criar o personagem. Entre de novo quando quiser.')
end)

AddEventHandler('playerDropped', function()
    local src = tonumber(source) or 0
    criando[src], donos[src] = nil, nil
    if corpos[src] then mostraCorpo(src, nil) end
end)

AddEventHandler('onResourceStop', function(nome)
    if nome ~= GetCurrentResourceName() then return end
    for src in pairs(criando) do
        SetPlayerRoutingBucket(src, 0)
        TriggerEvent('vimp_online:semCriacao', src)
    end
end)

RegisterCommand('refazerpersonagem', function(src, args)
    local function diz(texto)
        if src == 0 then print('[criador] ' .. texto) else TriggerClientEvent('chat:addMessage', src, { args = { 'personagem', texto } }) end
    end
    if src ~= 0 and not IsPlayerAceAllowed(src, 'command.refazerpersonagem') then
        return diz('Para mudar o seu personagem, va ate o ponto Mudar personagem no mapa.')
    end
    local alvo = math.tointeger(tonumber(args[1]))
    if not alvo or not GetPlayerName(alvo) then return diz('Uso: /refazerpersonagem <id do jogador>') end
    if criando[alvo] then return diz('Esse jogador ja esta criando o personagem.') end
    donos[alvo] = nil
    mostraCorpo(alvo, nil)
    TriggerEvent('vimp_online:refazer', alvo)
    diz(('%s vai criar o personagem de novo.'):format(GetPlayerName(alvo)))
end, false)

-- Um admin poe o ponto onde esta.
RegisterCommand('pontopersonagem', function(src)
    if src == 0 then return print('[criador] Use no jogo, no lugar em que o ponto deve ficar.') end
    local function diz(texto) TriggerClientEvent('chat:addMessage', src, { args = { 'personagem', texto } }) end
    if not IsPlayerAceAllowed(src, 'command.pontopersonagem') then return diz('So um admin pode mudar o ponto.') end
    local ped = GetPlayerPed(src)
    local c = ped and ped ~= 0 and GetEntityCoords(ped)
    if not c or (c.x == 0.0 and c.y == 0.0) then return diz('Nao deu para saber onde voce esta. Tente de novo.') end
    ponto = { x = c.x, y = c.y, z = c.z }
    SetResourceKvp(KVP_PONTO, ('%.2f %.2f %.2f'):format(c.x, c.y, c.z))
    TriggerClientEvent('vimp_criador:ponto', -1, ponto)
    diz('O ponto de mudar o personagem agora fica aqui.')
end, false)
