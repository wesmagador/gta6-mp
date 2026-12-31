-- vimp-criador (client): a tela de criacao do personagem, na primeira entrada no servidor, e depois no ponto do mapa (Ponto).
-- Uma capa cobre o jogo desde a entrada ate a criacao, ou o personagem de quem ja tem o seu, estar na tela.
-- O jogador fica parado e sozinho na sua dimensao, com uma camera na frente dele; cada escolha aparece no proprio corpo.
-- Teclado e mouse pela pagina (html/app.js), controle por aqui (botoes como os do Xbox: no DualSense A e o X, B o circulo). Nada e salvo antes de confirmar.
-- Tambem poe em cada jogador as medidas do corpo que o servidor manda: so aparecem em quem as poe.

local PAD = { cima = 0x0001, baixo = 0x0002, esq = 0x0004, dir = 0x0008, antes = 0x0100, depois = 0x0200, ok = 0x1000, volta = 0x2000 }
local REPETE_APOS, REPETE_CADA = 400, 120 -- ms segurando
local FOLGA = 0.25                        -- o que um analogico solto ainda marca
local MAX_FALHAS = 10 -- pecas seguidas que este corpo nao aceita, ate desistir da linha
local PRAZO_PECA = 10000 -- o jogo desiste de carregar uma peca aos 8 s, e o que ele veste e lido uma vez por segundo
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
local peloPad = false -- o ultimo comando veio do controle: a tela mostra os botoes dele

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

-- 'sim': aparece no corpo. 'nao': este corpo nao tem a peca. 'lento': o jogo aceitou e ela nao apareceu a tempo.
-- 'fora': o jogo dele nao deixa mudar pecas.
local function poe(linha, hash)
    local tinha = veste()
    local havia = {}
    for _, p in ipairs(tinha) do havia[p[1] .. ':' .. p[2]] = true end
    local ok, por = pede(hash, 0)
    if not ok then return por == 'unknown item' and 'nao' or (por == 'busy' or por == 'load failed') and 'lento' or 'fora', por end
    -- (Barbas, maquiagem e cores viram outras pecas: basta ter entrado uma. So ter saido alguma nao conta: e a de antes, atrasada.)
    local entrou = espera(PRAZO_PECA, function()
        for _, p in ipairs(veste()) do
            if p[1] == hash or not havia[p[1] .. ':' .. p[2]] then return true end
        end
        return false
    end)
    if not entrou then return 'lento', 'nao apareceu' end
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

-- Quem ja tem o seu comeca por ele, vestido como esta.
local function escolhaDe(criado)
    local n = novaEscolha()
    local lista = Rostos[criado.sexo]
    if not lista then return n end
    local i = math.tointeger(tonumber(criado.rosto)) or 1
    for k, r in ipairs(lista) do if r[3] == criado.modelo then i = k end end
    n.sexo, n.rosto[criado.sexo] = criado.sexo, lista[i] and i or 1
    for id in pairs(n.corpo[n.sexo]) do n.corpo[n.sexo][id] = math.tointeger(tonumber((criado.corpo or {})[id])) or n.corpo[n.sexo][id] end
    if GetEntityModel(PlayerPedId()) == math.tointeger(tonumber(criado.modelo)) and lista[i] and lista[i][3] == criado.modelo then
        n.base = veste()
        n.caras[criado.modelo] = { lista = { { refs = criado.refs, pecas = n.base, vestido = true } }, i = 1 }
    end
    return n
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
        local veio = poeRefs(cara.refs)
        if not veio or cara.vestido then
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
            local r, por = poe(linha, lista[n][1])
            -- (A demora do jogo nao e recusa: tenta outra vez a mesma, e nunca troca a escolha por isso.)
            if r == 'lento' and aberto and not fila[linha] and not fila.rosto then r, por = poe(linha, lista[n][1]) end
            if r ~= 'sim' then print(('[criador] %s %08X: %s (%s)'):format(linha, lista[n][1], r, tostring(por))) end
            if r == 'lento' then
                if aberto and not fila[linha] and not fila.rosto then
                    aviso = L.nome .. ': o jogo demorou a carregar esta peça. Ela continua escolhida; mude e volte para tentar de novo.'
                end
                return
            end
            if r == 'sim' then
                -- Um vestido saiu inteiro: o outro lado nao fica sem roupa.
                local outra = linha == 'cima' and 'baixo' or linha == 'baixo' and 'cima'
                if outra and not fila[outra] then
                    -- (So depois de a leitura assentar: no meio da troca o corpo aparece sem pecas que ele tem.)
                    local tem = espera(2500, function()
                        for _, p in ipairs(veste()) do if PECAS[outra].cats[p[3]] then return true end end
                        return false
                    end)
                    if not tem and aberto and not fila[outra] and not fila.rosto then e.posto[outra] = 1 pedePeca(outra, 1) end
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
    if id == 'criar' then return { id = id, tipo = 'acao', nome = e.mudando and 'Salvar as mudanças' or 'Criar este personagem', forte = true } end
    if id == 'rever' then return { id = id, tipo = 'acao', nome = 'Voltar e mudar algo' } end
    if id == 'sair' then return { id = id, tipo = 'acao', nome = e.mudando and 'Cancelar e ficar como estava' or 'Sair do servidor' } end
end

local AJUDA = {
    sexo = 'Muda os rostos, as medidas e as roupas da lista.',
    rosto = 'Cada número é um tipo de pessoa.',
    variacao = 'Para a direita, o jogo sorteia outra pessoa do mesmo tipo. Para a esquerda, você volta às que já viu.',
    sair = 'Sai sem criar. Na próxima entrada a criação abre de novo.',
    altura = 'Todos no servidor veem a sua altura e as suas medidas.',
    cabelo = 'Os nomes são os do jogo, em inglês.',
    cor = 'Vale para os cortes desta lista. O cabelo com que o rosto veio pode não mudar de cor.',
    criar = 'O personagem fica salvo no servidor. Para mudar depois, vá até o ponto Mudar personagem no mapa.',
}
local AJUDA_MUDANDO = {
    sair = 'Nada muda: você volta com o personagem que tinha.',
    criar = 'Troca o personagem salvo por este.',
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
        ajuda = aviso or (e.mudando and AJUDA_MUDANDO[ids[sel]]) or AJUDA[ids[sel]] or '', alerta = aviso ~= nil or ids[sel] == 'criar',
        titulo = e.mudando and 'Mude seu personagem' or 'Crie seu personagem', pad = peloPad,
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
    if type(d) ~= 'table' then return end
    if d.op ~= 'gira' and d.op ~= 'zoom' then peloPad = false end
    acao(d.op, d.a)
end)

-- O controle ---------------------------------------------------------------------------------------------------

local function eixo(v) v = tonumber(v) or 0.0 return math.abs(v) > FOLGA and v or 0.0 end

-- Cada quadro com a tela aberta. `p`: o que estava apertado antes, e desde quando.
local function controle(p)
    local b = GetGamepadButtons and GetGamepadButtons()
    if not b then p.antes, p.op = nil, nil return end -- (sem controle, ou o jogo nao esta na frente)
    local lx, ly, rx, ry = 0.0, 0.0, 0.0, 0.0
    if GetGamepadAxes then
        local x, y, x2, y2 = GetGamepadAxes()
        lx, ly, rx, ry = eixo(x), eixo(y), eixo(x2), eixo(y2)
    end
    -- O analogico esquerdo e as setas; solto a menos do que o que o apertou, para nao tremer no limite.
    local mais, op = p.op and 0.4 or 0.6, nil
    if math.abs(ly) >= math.abs(lx) then op = ly > mais and 'cima' or ly < -mais and 'baixo' or nil
    else op = lx > mais and 'dir' or lx < -mais and 'esq' or nil end
    for _, o in ipairs({ 'cima', 'baixo', 'esq', 'dir' }) do if b & PAD[o] ~= 0 then op = o end end
    local agora, antes = GetGameTimer(), p.antes
    p.antes = b
    -- (O que ja vinha apertado quando a tela abriu nao conta.)
    if not antes then p.op, p.quando = op, math.huge return end
    if op ~= p.op then
        p.op, p.quando = op, agora + REPETE_APOS
        if op then peloPad = true acao(op) end
    elseif op and agora >= p.quando then
        p.quando = agora + REPETE_CADA
        acao(op)
    end
    local novos = b & ~antes
    if novos ~= 0 and not peloPad then peloPad = true desenha() end
    if novos & PAD.ok ~= 0 then acao('ok') end
    if novos & PAD.volta ~= 0 then acao('volta') end
    if novos & PAD.antes ~= 0 then acao('passo', passo - 1) end
    if novos & PAD.depois ~= 0 then acao('passo', passo + 1) end
    local quadro = math.min(0.1, (GetFrameTime and GetFrameTime()) or 0.016)
    if rx ~= 0.0 then acao('gira', rx * 160.0 * quadro) end
    if ry ~= 0.0 then acao('zoom', ry * 1.5 * quadro) end
end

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

-- A capa -------------------------------------------------------------------------------------------------------

-- Cobre o jogo inteiro: na entrada ninguem ve a historia nem o corpo de outro. A pagina ja nasce coberta; se este script parar, ela se descobre.
local capa = { texto = 'Preparando o modo online', ate = GetGameTimer() + 120000 }

local function tiraCapa()
    if not capa then return end
    capa = nil
    nui({ type = 'capa', on = false })
    if not aberto then pcall(SetNuiFocus, false, false) end
end

local function poeCapa(texto, ms)
    local nova = capa == nil
    capa = { texto = texto, ate = GetGameTimer() + ms }
    nui({ type = 'capa', on = true, texto = texto })
    if nova and not aberto then pcall(SetNuiFocus, true, false) end
end

CreateThread(function()
    -- (Com o teclado na pagina, ninguem anda nem abre menu por baixo dela.)
    pcall(SetNuiFocusKeepInput, false)
    if not aberto then pcall(SetNuiFocus, true, false) end
    local visto = false
    while true do
        if capa then
            if not visto and PlayerPedId() ~= 0 and not GetIsLoadingScreenActive() and IsScreenFadedIn() then
                visto = true
                if not aberto then capa.ate = math.min(capa.ate, GetGameTimer() + 45000) end
            end
            if GetGameTimer() >= capa.ate then
                print('[criador] a capa saiu pelo tempo: ' .. capa.texto)
                tiraCapa()
            else
                nui({ type = 'capa', on = true, texto = capa.texto })
            end
        end
        Wait(1000)
    end
end)

local pronto = false -- o jogador esta no mundo

-- O personagem esta no lugar dele (vimp-online), ou nao ha nada a esperar.
RegisterNetEvent('vimp_criador:chegou', function() pronto = true if not aberto then tiraCapa() end end)

-- Abrir e fechar -----------------------------------------------------------------------------------------------

-- `volta`: o vimp-online ainda vai por o personagem no lugar.
fecha = function(volta)
    if not aberto then return end
    aberto = false
    if volta then poeCapa('Entrando no mundo', 30000) end
    fila, ocupado, aviso = {}, false, nil
    pcall(SetNuiFocus, volta == true, false)
    if SetGameKeyboardBlocked then pcall(SetGameKeyboardBlocked, false) end
    prende(false)
    nui({ type = 'fecha' })
    if not volta then tiraCapa() end
    TriggerEvent('vimp_criador:estado', false)
end

-- O jogo esta pronto uns 4 s depois de o mundo aparecer: antes disso o VI:MP ainda move o jogador.
local function mundo()
    if pronto then return end
    local desde
    while aberto do
        if PlayerPedId() ~= 0 and not GetIsLoadingScreenActive() and IsScreenFadedIn() then
            desde = desde or GetGameTimer()
            if GetGameTimer() - desde >= 4500 then pronto = true return end
        else
            desde = nil
        end
        Wait(100)
    end
end

-- `criado`: o personagem que ele tem e veio mudar.
local function abre(criado)
    if aberto then return end
    aberto = true
    local mudando = type(criado) == 'table'
    e, passo, sel, fila, giro, zoom, aviso, ocupado = mudando and escolhaDe(criado) or novaEscolha(), 1, 1, {}, 0.0, 0.0, nil, true
    e.mudando = mudando
    if not mudando then poeCapa('Preparando a criação do personagem', 90000) end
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
        -- (O corpo dele ja e o da escolha: nada a fazer.)
        if e.base then ocupado = false else pedeRosto(false) end
        desenha()
        local p = {}
        while aberto do
            controle(p)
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
                if aberto and nome == 'rosto' then tiraCapa() end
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
    if ok then fecha(true) else e.resposta = tostring(texto or 'Tente de novo.') end
end)

AddEventHandler('onResourceStop', function(nome)
    if nome ~= GetCurrentResourceName() or not aberto then return end
    fecha()
    pcall(RenderScriptCams, false, false, 0, true, false, 0)
end)

-- O ponto do mapa ----------------------------------------------------------------------------------------------

local ponto            -- { x, y, z }
local marca, blip, medido
local dentro = false

local function tiraPonto()
    if marca and DeleteWorldMarker then pcall(DeleteWorldMarker, marca) end
    if blip and RemoveBlip then pcall(RemoveBlip, Citizen and Citizen.PointerValueIntInitialized and Citizen.PointerValueIntInitialized(blip) or blip) end
    marca, blip, medido = nil, nil, nil
end

local function desenhaMarca()
    if not CreateWorldMarker then return end
    local ok, achou, chao = pcall(GetGroundZFor_3dCoord, ponto.x, ponto.y, ponto.z + 1.0)
    achou = ok and achou and math.abs(chao - ponto.z) < 3.0
    if marca and not achou then return end
    if marca then pcall(DeleteWorldMarker, marca) end
    -- markertype_cylinder: o circulo no chao, com uma luz baixa.
    local fez, id = pcall(CreateWorldMarker, 0x94FDAE17, ponto.x, ponto.y, (achou and chao or ponto.z - 0.9) + 0.05, 0.0, 0.0, 0.0, 2.6, 2.6, 0.45, 'COLOR_PINK', 220)
    marca, medido = fez and id or nil, achou
end

local function mostraBlip()
    if blip or not BlipAddForCoords then return end
    for _, estilo in ipairs({ 0x733B2524, 0x63351D54 }) do
        local ok, h = pcall(BlipAddForCoords, estilo, ponto.x, ponto.y, ponto.z)
        if ok and h and h ~= 0 then
            blip = h
            if SetBlipScale then pcall(SetBlipScale, h, 1.0) end
            if SetBlipCustomName then pcall(SetBlipCustomName, h, 'Mudar personagem') end
            return
        end
    end
end

local pediu = -10000
local function mudar()
    if not dentro or aberto or capa or GetGameTimer() - pediu < 3000 then return end
    pediu = GetGameTimer()
    TriggerServerEvent('vimp_criador:mudar')
end

RegisterCommand('mudarpersonagem', mudar, false)
if RegisterKeyMapping then RegisterKeyMapping('mudarpersonagem', 'Mudar o personagem, no ponto do mapa', 'keyboard', 'E') end

RegisterNetEvent('vimp_criador:ponto', function(p)
    tiraPonto()
    ponto = type(p) == 'table' and { x = p.x + 0.0, y = p.y + 0.0, z = p.z + 0.0 } or nil
end)

CreateThread(function()
    local antes
    while true do
        local ped, perto = PlayerPedId(), false
        local espera = 500
        if ponto and ped ~= 0 and not capa and not aberto then
            mostraBlip()
            local c = GetEntityCoords(ped)
            local d = math.sqrt((c.x - ponto.x) ^ 2 + (c.y - ponto.y) ^ 2)
            if d < 120.0 and (not marca or (not medido and d < 60.0)) then desenhaMarca()
            elseif d > 150.0 and marca then pcall(DeleteWorldMarker, marca) marca, medido = nil, nil end
            perto = d < 1.6 and math.abs(c.z - ponto.z) < 2.5 and not IsEntityDead(ped) and not IsPedInAnyVehicle(ped, false)
            if d < 15.0 then espera = 100 end
        end
        if perto ~= dentro then
            dentro, antes = perto, nil
            nui({ type = 'ponto', on = perto })
        end
        if dentro then
            espera = 0
            local b = GetGamepadButtons and GetGamepadButtons()
            if b and antes and b & ~antes & PAD.dir ~= 0 then mudar() end
            antes = b or nil
        end
        Wait(espera)
    end
end)

AddEventHandler('onResourceStop', function(nome) if nome == GetCurrentResourceName() then tiraPonto() end end)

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
