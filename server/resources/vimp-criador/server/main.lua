-- vimp-criador (server): quem ainda nao tem personagem cria um antes de jogar. Aqui a escolha e conferida; quem guarda e o vimp-online,
-- junto com o perfil. Depois de criado nao se troca: so um admin pode mandar refazer (/refazerpersonagem <id>).

local SOZINHO = 5000 -- cada um cria numa dimensao so dele: SOZINHO + id
local MAX_PECAS, MAX_REFS = 64, 4096

-- O que faz a pessoa (cabeca, olhos, dentes, cilios, sobrancelha, pele): nao muda com a roupa. As categorias do jogo.
local IDENTIDADE = {}
for _, nome in ipairs({ 'heads', 'eyes', 'teeth', 'eyelashes', 'eyecaps', 'brows', 'browscolor', 'lashes', 'lashescolor', 'skintone' }) do
    for _, antes in ipairs({ '', 'alt', 'proxy' }) do IDENTIDADE[GetHashKey(antes .. nome) & 0xFFFFFFFF] = true end
end

local criando = {} -- [src] = true
local corpos = {}  -- [src] = { altura =, peso =, ... }

local function comeca(src)
    if not GetPlayerName(src) then return end
    criando[src] = true
    SetPlayerRoutingBucket(src, SOZINHO + src)
    TriggerClientEvent('vimp_criador:abrir', src)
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
    local corpo = LerMedidas(type(criado) == 'table' and criado.corpo, criado.sexo)
    if corpo then mostraCorpo(src, corpo) end
end)

-- O jogo dele carregou este resource (talvez depois do pedido para abrir).
RegisterNetEvent('vimp_criador:pronto', function()
    local src = tonumber(source)
    if not src or src <= 0 then return end
    for de, corpo in pairs(corpos) do TriggerClientEvent('vimp_criador:corpo', src, de, corpo) end
    if criando[src] then TriggerClientEvent('vimp_criador:abrir', src) end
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
    termina(src)
    mostraCorpo(src, corpo)
    TriggerClientEvent('vimp_criador:resposta', src, true)
    -- (Daqui o vimp-online guarda e devolve o jogador ao mundo.)
    TriggerEvent('vimp_online:criado', src, criado, pecas)
    print(('[criador] %s criou o personagem (%s, rosto %d)'):format(tostring(GetPlayerName(src)), criado.sexo, criado.rosto))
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
    if src and criando[src] then DropPlayer(src, 'Você saiu antes de criar o personagem. Entre de novo quando quiser.') end
end)

AddEventHandler('playerDropped', function()
    local src = tonumber(source) or 0
    criando[src] = nil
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
        return diz('Seu personagem e definitivo. So um admin pode mandar refazer.')
    end
    local alvo = math.tointeger(tonumber(args[1]))
    if not alvo or not GetPlayerName(alvo) then return diz('Uso: /refazerpersonagem <id do jogador>') end
    if criando[alvo] then return diz('Esse jogador ja esta criando o personagem.') end
    mostraCorpo(alvo, nil)
    TriggerEvent('vimp_online:refazer', alvo)
    diz(('%s vai criar o personagem de novo.'):format(GetPlayerName(alvo)))
end, false)
