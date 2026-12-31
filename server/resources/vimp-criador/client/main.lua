-- vimp-criador (client): a tela de criacao do personagem, na primeira entrada no servidor.
-- O jogador fica parado e sozinho na sua dimensao, com uma camera na frente dele; cada escolha aparece no proprio corpo.
-- Teclado e mouse pela pagina (html/app.js), controle por aqui. Nada e salvo antes de confirmar.
-- Tambem poe em cada jogador as medidas do corpo que o servidor manda: so aparecem em quem as poe.

local PAD = { cima = 0x0001, baixo = 0x0002, esq = 0x0004, dir = 0x0008, lb = 0x0100, rb = 0x0200, ok = 0x1000, volta = 0x2000 }
local MAX_FALHAS = 10 -- pecas seguidas que este corpo nao aceita, ate desistir da linha
local GRUPOS = { jovem = 'Jovem', adulto = 'Adulto', maduro = 'Maduro', forte = 'Corpo grande', historia = 'Da história' }

local function cats(...)
    local t = {}
    for _, nome in ipairs({ ... }) do
        for _, antes in ipairs({ '', 'alt', 'proxy' }) do t[GetHashKey(antes .. nome) & 0xFFFFFFFF] = true end
    end
    return t
end

-- As linhas de pecas: `cats` sao as categorias do jogo que uma escolha substitui; `nenhum`: pode ficar sem.
local PECAS = {
    cabelo    = { nome = 'Corte de cabelo', cats = cats('hair') },
    cor       = { nome = 'Cor do cabelo', cats = cats('haircolor'), refaz = true },
    barba     = { nome = 'Barba', cats = cats('beard'), nenhum = 'Sem barba', so = 'm' },
    maquiagem = { nome = 'Maquiagem', so = 'f',
                  cats = cats('makeupfacefull', 'makeupbrows', 'makeuplashes', 'makeuplipstick', 'makeupeyeshadow', 'makeupeyeliner') },
    cima      = { nome = 'Parte de cima', cats = cats('tshirts', 'shirts', 'tanktops', 'sweatshirts', 'hoodies', 'dress', 'costume') },
    jaqueta   = { nome = 'Jaqueta', cats = cats('jackets', 'coats', 'vests', 'gilets'), nenhum = 'Sem jaqueta' },
    baixo     = { nome = 'Parte de baixo', cats = cats('pants', 'shorts', 'skirts', 'dress', 'costume') },
    calcado   = { nome = 'Calçado', cats = cats('shoes', 'boots') },
    chapeu    = { nome = 'Chapéu', cats = cats('hats', 'helmets', 'haircaps', 'bandanas'), nenhum = 'Sem chapéu' },
    oculos    = { nome = 'Óculos', cats = cats('shades', 'goggles'), nenhum = 'Sem óculos' },
}
local PASSOS = {
    { id = 'pessoa', nome = 'Pessoa', camera = 'rosto', linhas = { 'sexo', 'rosto', 'variacao', 'sair' } },
    { id = 'corpo',  nome = 'Corpo',  camera = 'corpo', linhas = {} },
    { id = 'cabelo', nome = 'Cabelo', camera = 'rosto', linhas = { 'cabelo', 'cor', 'barba', 'maquiagem' } },
    { id = 'roupa',  nome = 'Roupa',  camera = 'corpo', linhas = { 'cima', 'jaqueta', 'baixo', 'calcado', 'chapeu', 'oculos' } },
    { id = 'fim',    nome = 'Confirmar', camera = 'corpo', linhas = { 'criar', 'rever' } },
}

local aberto = false
local e         -- a escolha em curso (novaEscolha)
local passo, sel = 1, 1
local fila = {}  -- trabalhos a fazer no jogo, por nome: o mais novo de cada nome vale
local ocupado, aviso = false, nil
local giro, zoom = 0.0, 0.0
local corpos = {} -- [id no servidor] = medidas

local function nui(m) pcall(SendNUIMessage, m) end

local function espera(ms, pronto)
    local ate = GetGameTimer() + ms
    repeat
        local v = pronto()
        if v then return v end
        Wait(100)
    until not aberto or GetGameTimer() >= ate
    return false
end

-- O que ele veste -----------------------------------------------------------------------------------------------

local function veste()
    local t = {}
    for _, p in ipairs(GetPlayerOutfit() or {}) do
        if p.hash and p.hash ~= 0 then
            t[#t + 1] = { p.hash & 0xFFFFFFFF, (p.variant or 0) & 0xFFFFFFFF, (p.category or 0) & 0xFFFFFFFF }
        end
    end
    return t
end

local function assinatura(pecas)
    local s = {}
    for i, p in ipairs(pecas) do s[i] = p[1] .. ':' .. p[2] end
    table.sort(s)
    return table.concat(s, ',')
end

-- Pede ate o jogo aceitar. Devolve true, ou false e o motivo.
local function pede(hash, variante, tira)
    if not SetPlayerOutfitPiece then return false, 'not available' end
    local ok, por
    espera(8000, function()
        ok, por = SetPlayerOutfitPiece(hash, variante, tira or false)
        return ok or por ~= 'busy'
    end)
    return ok, por
end

-- Tira o que esta nessas categorias, menos `fica` (`quais`: so destas pecas).
local function tiraDe(lista, fica, quais)
    for _, p in ipairs(quais or veste()) do
        if lista[p[3]] and p[1] ~= fica then
            pede(p[1], p[2], true)
            Wait(150)
        end
    end
end

-- 'sim': aparece no corpo. 'nao': este corpo nao tem a peca. 'fora': o jogo dele nao deixa mudar pecas.
local function poe(linha, hash)
    local tinha = veste()
    local antes = assinatura(tinha)
    local ok, por = pede(hash, 0)
    if not ok then return (por == 'unknown item' or por == 'load failed') and 'nao' or 'fora' end
    -- (O que ele veste e lido uma vez por segundo. Barbas, maquiagem e cores viram outras pecas: basta ter mudado.)
    local mudou = espera(4500, function()
        local agora = veste()
        for _, p in ipairs(agora) do if p[1] == hash then return true end end
        return assinatura(agora) ~= antes
    end)
    if not mudou then return 'nao' end
    -- (So o que ja estava: uma barba entra com outras pecas que a dela.)
    local ainda = {}
    for _, p in ipairs(veste()) do ainda[p[1]] = true end
    local velhas = {}
    for _, p in ipairs(tinha) do if ainda[p[1]] then velhas[#velhas + 1] = p end end
    tiraDe(PECAS[linha].cats, hash, velhas)
    if PECAS[linha].refaz and RebuildPlayerOutfit then
        espera(3000, function() return (RebuildPlayerOutfit()) end)
        Wait(1200)
    end
    return 'sim'
end

-- A escolha -----------------------------------------------------------------------------------------------------

local function corpoNormal(sexo)
    local c = {}
    for _, m in ipairs(Medidas) do if not m.so or m.so == sexo then c[m.id] = m.normal end end
    return c
end

local function novaEscolha()
    return {
        sexo = 'm',
        rosto = { m = 1, f = 1 },
        corpo = { m = corpoNormal('m'), f = corpoNormal('f') },
        caras = {},     -- [chave do modelo] = { lista = { { refs =, pecas = } }, i = }
        posto = {},     -- [linha] = numero da peca no catalogo; 0 como veio, -1 nenhum
        naoServe = {},  -- [chave do modelo] = { [hash] = true, [linha] = true }
        ruins = {},     -- [chave do modelo] = true: o jogo nao o faz
        base = nil,     -- as pecas com que o rosto veio
    }
end

local function rostoAtual() return Rostos[e.sexo][e.rosto[e.sexo]] end
local function chaveAtual() return rostoAtual()[3] end
local function caras()
    local k = chaveAtual()
    e.caras[k] = e.caras[k] or { lista = {}, i = 1 }
    return e.caras[k]
end
local function serve(hash) local n = e.naoServe[chaveAtual()] return not (n and n[hash]) end
local function naoServe(oque)
    local k = chaveAtual()
    e.naoServe[k] = e.naoServe[k] or {}
    e.naoServe[k][oque] = true
end

local function poeCorpo(ped, corpo)
    if not SetPedBodyShape then return end
    local forma, tamanho = Controles(corpo)
    local ok, por = SetPedBodyShape(ped, forma)
    SetPedBodyScale(ped, tamanho)
    return ok or por
end

local function prende(sim)
    local ped = PlayerPedId()
    pcall(FreezeEntityPosition, ped, sim)
    pcall(SetEntityInvincible, ped, sim)
end

local function trocaModelo(chave)
    local quero = math.tointeger(tonumber(chave))
    if GetEntityModel(PlayerPedId()) == quero then return true end
    pcall(FreezeEntityPosition, PlayerPedId(), false)
    if not espera(8000, function() return SetPlayerModel(PlayerId(), chave) end) then return false end
    espera(20000, function() local s = GetPlayerModelChangeState() return s == 2 or s == -1 end)
    local ok = GetEntityModel(PlayerPedId()) == quero
    prende(true)
    return ok
end

local function poeRefs(refs)
    if not refs or not SetPlayerOutfitRefs then return false end
    for _ = 1, 3 do
        if espera(5000, function() return (SetPlayerOutfitRefs(refs)) end) then
            espera(16000, function() local s = GetPlayerOutfitRefsState() return s == 2 or s == -1 end)
            if GetPlayerOutfitRefsState() == 2 then return true end
        end
        if not aberto then return false end
    end
    return false
end

-- Um rosto: o modelo, e a variacao ja vista dele ou uma nova. `nova`: o jogo sorteia outra pessoa do mesmo modelo.
local function fazRosto(nova)
    local chave, c = chaveAtual(), caras()
    if nova and GetEntityModel(PlayerPedId()) == math.tointeger(tonumber(chave)) then
        -- (Pedir o modelo que ja tem nao faz nada: passa por outro.)
        local lista = Rostos[e.sexo]
        trocaModelo(lista[e.rosto[e.sexo] % #lista + 1][3])
    end
    if not trocaModelo(chave) then
        e.ruins[chave] = true
        return false
    end
    local cara = not nova and c.lista[c.i]
    if cara then
        if not poeRefs(cara.refs) then
            local itens, variantes = {}, {}
            for i, p in ipairs(cara.pecas) do itens[i], variantes[i] = p[1], p[2] end
            espera(8000, function() return (SetPlayerOutfit(itens, variantes)) end)
        end
        Wait(1500)
    else
        -- Ate a leitura do que veste parar de mudar.
        local antes, igual = nil, 0
        espera(8000, function()
            local agora = assinatura(veste())
            igual = (agora ~= '' and agora == antes) and igual + 1 or 0
            antes = agora
            return igual >= 12
        end)
        local refs = GetPlayerOutfitRefs and espera(3000, function() return (GetPlayerOutfitRefs()) end) or nil
        c.lista[#c.lista + 1] = { refs = refs or nil, pecas = veste() }
        c.i = #c.lista
        cara = c.lista[c.i]
    end
    e.base = cara.pecas
    e.posto = {}
    poeCorpo(PlayerPedId(), e.corpo[e.sexo])
    return true
end

local desenha

local function trabalha(nome, faz, atraso)
    fila[nome] = { faz = faz, em = GetGameTimer() + (atraso or 0) }
end

local function pedeRosto(nova, dir)
    -- As pecas eram do outro corpo.
    fila = {}
    trabalha('rosto', function()
        local lista = Rostos[e.sexo]
        for _ = 1, 4 do
            if fazRosto(nova) then return end
            if not aberto or fila.rosto then return end
            repeat
                e.rosto[e.sexo] = (e.rosto[e.sexo] - 1 + (dir or 1)) % #lista + 1
            until not e.ruins[chaveAtual()] or next(e.ruins) == nil
            desenha()
            nova = false
        end
        e.semRosto = true
    end, nova and 0 or 450)
end

local pedePeca
pedePeca = function(linha, dir)
    trabalha(linha, function()
        local L, lista = PECAS[linha], Catalogo[e.sexo][linha] or {}
        local falhas = 0
        while aberto and not fila[linha] and not fila.rosto do
            local n = e.posto[linha] or 0
            if n <= 0 then
                tiraDe(L.cats, nil)
                if n == 0 then
                    for _, p in ipairs(e.base or {}) do if L.cats[p[3]] then pede(p[1], p[2]) Wait(400) end end
                end
                return
            end
            local r = poe(linha, lista[n][1])
            if r == 'sim' then
                -- Um vestido saiu inteiro: o outro lado nao fica sem roupa.
                local outra = linha == 'cima' and 'baixo' or linha == 'baixo' and 'cima'
                if outra and not fila[outra] then
                    local tem = false
                    for _, p in ipairs(veste()) do tem = tem or PECAS[outra].cats[p[3]] end
                    if not tem then e.posto[outra] = 1 pedePeca(outra, 1) end
                end
                return
            end
            if r == 'fora' then falhas = MAX_FALHAS else naoServe(lista[n][1]) falhas = falhas + 1 end
            if fila[linha] then return end
            if falhas >= MAX_FALHAS then
                naoServe(linha)
                e.posto[linha] = 0
                aviso = L.nome .. ': este rosto só usa o que já tem.'
                return
            end
            repeat n = n + dir until n < 1 or n > #lista or serve(lista[n][1])
            e.posto[linha] = (n >= 1 and n <= #lista) and n or 0
            desenha()
        end
    end, 450)
end

-- A tela --------------------------------------------------------------------------------------------------------

local function linhasDe(p)
    if PASSOS[p].id == 'corpo' then
        local t = {}
        for _, m in ipairs(Medidas) do if not m.so or m.so == e.sexo then t[#t + 1] = m.id end end
        return t
    end
    local t, historia = {}, rostoAtual()[1] == 'historia'
    for _, id in ipairs(PASSOS[p].linhas) do
        local L = PECAS[id]
        local tem = true
        if L then
            tem = (not L.so or L.so == e.sexo) and not (e.naoServe[chaveAtual()] and e.naoServe[chaveAtual()][id])
            -- As barbas e a maquiagem do barbeiro so servem nos dois corpos da historia; nos outros, a barba com que o rosto veio pode sair.
            if tem and id == 'maquiagem' then tem = historia end
            if tem and id == 'barba' and not historia then
                tem = false
                for _, x in ipairs(e.base or {}) do if L.cats[x[3]] then tem = true end end
            end
        end
        if tem then t[#t + 1] = id end
    end
    return t
end

local function medida(id) for _, m in ipairs(Medidas) do if m.id == id then return m end end end

local function mostraLinha(id)
    local L, m = PECAS[id], medida(id)
    if L then
        local lista, n = Catalogo[e.sexo][id] or {}, e.posto[id] or 0
        if id == 'barba' and rostoAtual()[1] ~= 'historia' then lista = {} end
        if n == 0 then return { id = id, tipo = 'opcao', nome = L.nome, valor = 'Como veio' } end
        if n < 0 then return { id = id, tipo = 'opcao', nome = L.nome, valor = L.nenhum } end
        return { id = id, tipo = 'opcao', nome = L.nome, valor = lista[n][2], conta = n .. '/' .. #lista }
    end
    if m then
        local v = e.corpo[e.sexo][id]
        return { id = id, tipo = 'barra', nome = m.nome, valor = id == 'altura' and (v .. '%') or (v > 0 and '+' .. v or tostring(v)),
                 min = m.min, max = m.max, v = v }
    end
    if id == 'sexo' then return { id = id, tipo = 'opcao', nome = 'Sexo', valor = e.sexo == 'm' and 'Masculino' or 'Feminino' } end
    if id == 'rosto' then
        return { id = id, tipo = 'opcao', nome = 'Rosto', valor = GRUPOS[rostoAtual()[1]], conta = e.rosto[e.sexo] .. '/' .. #Rostos[e.sexo] }
    end
    if id == 'variacao' then
        local c = caras()
        return { id = id, tipo = 'opcao', nome = 'Variação', valor = 'Pessoa ' .. c.i, conta = c.i .. '/' .. math.max(1, #c.lista) }
    end
    if id == 'criar' then return { id = id, tipo = 'acao', nome = 'Criar este personagem', forte = true } end
    if id == 'rever' then return { id = id, tipo = 'acao', nome = 'Voltar e mudar algo' } end
    if id == 'sair' then return { id = id, tipo = 'acao', nome = 'Sair do servidor' } end
end

local AJUDA = {
    sexo = 'Muda os rostos, as medidas e as roupas da lista.',
    rosto = 'Cada número é um tipo de pessoa. Depois de criado, o rosto não muda mais.',
    variacao = 'Para a direita, o jogo sorteia outra pessoa do mesmo tipo. Para a esquerda, você volta às que já viu.',
    sair = 'Sai sem criar. Na próxima entrada a criação abre de novo.',
    altura = 'Todos no servidor veem a sua altura e as suas medidas.',
    cabelo = 'Os nomes são os do jogo, em inglês.',
    cor = 'Vale para os cortes desta lista. O cabelo com que o rosto veio pode não mudar de cor.',
    criar = 'O personagem fica salvo no servidor e NÃO pode ser trocado depois. A roupa você troca quando quiser.',
}

desenha = function(som)
    if not aberto then return end
    local ids, linhas = linhasDe(passo), {}
    sel = math.max(1, math.min(sel, #ids))
    for i, id in ipairs(ids) do linhas[i] = mostraLinha(id) end
    local passos = {}
    for i, p in ipairs(PASSOS) do passos[i] = p.nome end
    nui({
        type = 'tela', passos = passos, passo = passo, linhas = linhas, sel = sel, som = som, ocupado = ocupado or next(fila) ~= nil,
        ajuda = aviso or AJUDA[ids[sel]] or '', alerta = aviso ~= nil or ids[sel] == 'criar',
    })
end

local function vaiPara(p)
    if p < 1 or p > #PASSOS or (e.enviando) then return end
    passo, sel, aviso, zoom = p, 1, nil, 0.0
    desenha('ok')
end

local function muda(id, dir)
    aviso = nil
    local L, m = PECAS[id], medida(id)
    if L then
        local lista = Catalogo[e.sexo][id] or {}
        if id == 'barba' and rostoAtual()[1] ~= 'historia' then lista = {} end
        local menor, n = L.nenhum and -1 or 0, e.posto[id] or 0
        repeat
            n = n + dir
            if n > #lista then n = menor elseif n < menor then n = #lista end
        until n <= 0 or serve(lista[n][1])
        e.posto[id] = n
        pedePeca(id, dir)
    elseif m then
        local c = e.corpo[e.sexo]
        c[id] = math.max(m.min, math.min(m.max, c[id] + dir))
        trabalha('corpo', function() poeCorpo(PlayerPedId(), e.corpo[e.sexo]) end, 50)
    elseif id == 'sexo' then
        e.sexo = e.sexo == 'm' and 'f' or 'm'
        pedeRosto(false)
    elseif id == 'rosto' then
        local n = #Rostos[e.sexo]
        for _ = 1, n do
            e.rosto[e.sexo] = (e.rosto[e.sexo] - 1 + dir) % n + 1
            if not e.ruins[chaveAtual()] then break end
        end
        pedeRosto(false, dir)
    elseif id == 'variacao' then
        local c = caras()
        if dir > 0 and c.i >= #c.lista then
            -- (Um sorteio por vez: cada um leva alguns segundos.)
            if not ocupado and not fila.rosto then pedeRosto(true) end
        else
            c.i = math.max(1, c.i + dir)
            pedeRosto(false)
        end
    else
        return
    end
    desenha('nav')
end

local fecha

local function envia()
    if e.enviando then return end
    e.enviando = true
    trabalha('enviar', function()
        aviso = 'Salvando o personagem...'
        desenha()
        Wait(1200) -- o que ele veste e lido uma vez por segundo
        local pecas = {}
        for _, p in ipairs(veste()) do if #pecas < 64 then pecas[#pecas + 1] = p end end
        local c = caras()
        e.resposta = nil
        TriggerServerEvent('vimp_criador:criar', {
            sexo = e.sexo, rosto = e.rosto[e.sexo], corpo = e.corpo[e.sexo], pecas = pecas, refs = c.lista[c.i] and c.lista[c.i].refs,
        })
        espera(12000, function() return e.resposta ~= nil end)
        if not aberto then return end
        aviso = e.resposta or 'O servidor não respondeu. Tente de novo.'
        e.enviando = false
        desenha('volta')
    end)
end

local function age(id)
    if id == 'criar' then envia()
    elseif id == 'rever' then vaiPara(1)
    elseif id == 'sair' then TriggerServerEvent('vimp_criador:sair')
    else vaiPara(passo + 1) end
end

local function acao(op, a)
    if not aberto or not e or e.enviando then return end
    local ids = linhasDe(passo)
    if op == 'cima' then sel = (sel - 2) % #ids + 1 aviso = nil desenha('nav')
    elseif op == 'baixo' then sel = sel % #ids + 1 aviso = nil desenha('nav')
    elseif op == 'esq' then muda(ids[sel], -1)
    elseif op == 'dir' then muda(ids[sel], 1)
    elseif op == 'ok' then age(ids[sel])
    elseif op == 'volta' then vaiPara(passo - 1)
    elseif op == 'passo' then vaiPara(math.tointeger(tonumber(a)) or passo)
    elseif op == 'linha' and ids[math.tointeger(tonumber(a)) or 0] then sel = math.tointeger(tonumber(a)) aviso = nil desenha()
    elseif op == 'gira' then giro = (giro + (tonumber(a) or 0.0)) % 360.0
    elseif op == 'zoom' then zoom = math.max(-0.5, math.min(1.0, zoom + (tonumber(a) or 0.0))) end
end

RegisterNUICallback('acao', function(d, cb)
    pcall(cb, { ok = true })
    if type(d) == 'table' then acao(d.op, d.a) end
end)

-- Camera -------------------------------------------------------------------------------------------------------

-- distancia, altura do olho e altura do alvo (do centro do corpo, m), abertura e quanto o corpo fica a direita do painel
local CAMERAS = { rosto = { 1.05, 0.68, 0.64, 38.0, 0.22 }, corpo = { 3.3, 0.35, 0.0, 45.0, 0.75 } }

local function camera()
    local cam = CreateCameraWithParams and CreateCameraWithParams(0x019286A9, vector3(0.0, 0.0, 0.0), vector3(0.0, 0.0, 0.0), 45.0, false, 2) or 0
    if (not cam or cam == 0) and CreateCamera then cam = CreateCamera(0x019286A9, true) end
    if not cam or cam == 0 then print('[criador] sem camera propria: fica a do jogo') return end
    SetCamActive(cam, true)
    local v
    while aberto do
        local ped = PlayerPedId()
        if ped ~= 0 then
            local q, c = CAMERAS[PASSOS[passo].camera], GetEntityCoords(ped)
            local alto = e.corpo[e.sexo].altura / 100
            local alvo = { q[1] * (1.0 - zoom * 0.5), q[2] * alto, q[3] * alto, q[4], q[5] * (1.0 - zoom * 0.5) }
            v = v or alvo
            for i = 1, 5 do v[i] = v[i] + (alvo[i] - v[i]) * 0.12 end
            local a = math.rad(e.rumo + giro)
            local fx, fy = -math.sin(a), math.cos(a) -- para onde o corpo olha
            local dx, dy = fy * v[5], -fx * v[5]     -- a esquerda de quem o ve: o alvo vai para la, e o corpo para a direita da tela
            SetCamCoord(cam, c.x + fx * v[1] + dx, c.y + fy * v[1] + dy, c.z + v[2])
            PointCamAtCoord(cam, c.x + dx, c.y + dy, c.z + v[3])
            SetCamFov(cam, v[4])
            RenderScriptCams(true, false, 0, true, false, 0)
            -- De noite, uma luz na frente.
            if DrawLightWithRange then DrawLightWithRange(c.x + fx * 1.6 + dx, c.y + fy * 1.6 + dy, c.z + 1.0, 255, 244, 230, 4.0, 1.2) end
        end
        Wait(0)
    end
    RenderScriptCams(false, false, 0, true, false, 0)
    SetCamActive(cam, false)
    DestroyCam(cam, false)
end

-- Abrir e fechar -----------------------------------------------------------------------------------------------

fecha = function()
    if not aberto then return end
    aberto = false
    fila, ocupado, aviso = {}, false, nil
    pcall(SetNuiFocus, false, false)
    if SetGameKeyboardBlocked then pcall(SetGameKeyboardBlocked, false) end
    prende(false)
    nui({ type = 'fecha' })
    TriggerEvent('vimp_criador:estado', false)
end

-- O jogo esta pronto uns 4 s depois de o mundo aparecer: antes disso o VI:MP ainda move o jogador.
local function mundo()
    local desde
    while aberto do
        if PlayerPedId() ~= 0 and not GetIsLoadingScreenActive() and IsScreenFadedIn() then
            desde = desde or GetGameTimer()
            if GetGameTimer() - desde >= 4500 then return end
        else
            desde = nil
        end
        Wait(100)
    end
end

local function abre()
    if aberto then return end
    aberto = true
    e, passo, sel, fila, giro, zoom, aviso, ocupado = novaEscolha(), 1, 1, {}, 0.0, 0.0, nil, true
    TriggerEvent('vimp_criador:estado', true)
    CreateThread(function()
        mundo()
        if not aberto then return end
        local rumo = GetEntityHeading(PlayerPedId()) or 0.0
        e.rumo = math.abs(rumo) <= 6.2932 and math.deg(rumo) or rumo
        prende(true)
        pcall(SetNuiFocusKeepInput, false)
        pcall(SetNuiFocus, true, true)
        if SetGameKeyboardBlocked then pcall(SetGameKeyboardBlocked, true) end
        CreateThread(function()
            local ok, por = pcall(camera)
            if not ok then
                print('[criador] camera: ' .. tostring(por))
                pcall(RenderScriptCams, false, false, 0, true, false, 0)
            end
        end)
        pedeRosto(false)
        desenha()
        local pad = GetGamepadButtons and GetGamepadButtons() or 0
        while aberto do
            -- O controle.
            local b = GetGamepadButtons and GetGamepadButtons() or 0
            local novos = b & ~pad
            pad = b
            for op, bit in pairs({ cima = PAD.cima, baixo = PAD.baixo, esq = PAD.esq, dir = PAD.dir, ok = PAD.ok, volta = PAD.volta }) do
                if novos & bit ~= 0 then acao(op) end
            end
            if b & PAD.lb ~= 0 then acao('gira', -2.0) elseif b & PAD.rb ~= 0 then acao('gira', 2.0) end
            Wait(0)
        end
    end)
    -- O que muda no jogo, um de cada vez.
    CreateThread(function()
        while aberto do
            local nome, menor
            for n, t in pairs(fila) do
                if t.em <= GetGameTimer() and (not menor or t.em < menor) then nome, menor = n, t.em end
            end
            if nome then
                local t = fila[nome]
                fila[nome], ocupado = nil, true
                desenha()
                local ok, por = pcall(t.faz)
                ocupado = false
                if not ok then
                    print('[criador] ' .. nome .. ': ' .. tostring(por))
                    if e.enviando then e.enviando, aviso = false, 'Não deu certo. Tente de novo.' end
                    if nome == 'rosto' then e.semRosto = true end
                end
                if aberto and e.semRosto and not next(e.caras[chaveAtual()] and e.caras[chaveAtual()].lista or {}) then
                    -- Nem um rosto veio: ninguem fica preso aqui.
                    TriggerServerEvent('vimp_criador:falhou', 'nenhum rosto: ' .. tostring(por or GetPlayerModelChangeState()))
                    fecha()
                end
                if aberto then e.semRosto = nil end
                desenha()
            else
                Wait(50)
            end
        end
    end)
end

RegisterNetEvent('vimp_criador:abrir', abre)

RegisterNetEvent('vimp_criador:resposta', function(ok, texto)
    if not aberto then return end
    if ok then fecha() else e.resposta = tostring(texto or 'Tente de novo.') end
end)

AddEventHandler('onResourceStop', function(nome)
    if nome ~= GetCurrentResourceName() or not aberto then return end
    fecha()
    pcall(RenderScriptCams, false, false, 0, true, false, 0)
end)

-- As medidas de cada um -----------------------------------------------------------------------------------------

RegisterNetEvent('vimp_criador:corpo', function(id, corpo)
    id = tonumber(id)
    if not id then return end
    corpos[id] = type(corpo) == 'table' and { corpo = corpo } or nil
    if not corpos[id] and ResetPedBody then
        local i = GetPlayerFromServerId(id)
        if i and i ~= -1 and GetPlayerPed(i) ~= 0 then pcall(ResetPedBody, GetPlayerPed(i)) end
    end
end)

CreateThread(function()
    Wait(1000)
    TriggerServerEvent('vimp_criador:pronto')
    while true do
        local eu = GetPlayerServerId(PlayerId())
        for id, c in pairs(corpos) do
            local ped = 0
            if id == eu then
                ped = aberto and 0 or PlayerPedId()
            else
                local i = GetPlayerFromServerId(id)
                ped = i and i ~= -1 and GetPlayerPed(i) or 0
            end
            if ped == 0 then
                c.ped = nil
            else
                -- Um corpo novo (outro modelo, ou voltou para perto) precisa de tudo de novo; o que nao pegou, mais algumas vezes.
                local modelo = GetEntityModel(ped)
                if c.ped ~= ped or c.modelo ~= modelo then c.ped, c.modelo, c.vezes, c.posto = ped, modelo, 0, false end
                if not c.posto and c.vezes < 20 then
                    c.vezes = c.vezes + 1
                    c.posto = poeCorpo(ped, c.corpo) == true
                end
            end
        end
        Wait(2000)
    end
end)
