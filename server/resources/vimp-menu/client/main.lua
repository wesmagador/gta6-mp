-- vimp-menu (client): Menu de Interacao estilo GTA Online aberto com a tecla B.
-- Teclado/Mouse (via NUI Focus): B abre/fecha, Setas/WASD ou Mouse navegam, Enter/Clique confirma, Backspace volta, Esc/B/fora fecha.
-- Controle: D-Pad navega/troca, A/X confirma, B/O volta.

local VK_ESCAPE = 0x1B

local PAD_UP    = 0x0001
local PAD_DOWN  = 0x0002
local PAD_LEFT  = 0x0004
local PAD_RIGHT = 0x0008
local PAD_A     = 0x1000
local PAD_B     = 0x2000

local isOpen = false
local lastToggleAt = 0
local stack = {} -- { { id = 'root', sel = 1, opts = {} }, ... }
local lastPad = 0

local storeOptions = {
    { label = 'Progen Emerus (GTA$ 450.000)', cmd = 'comprar 1' },
    { label = 'Pegassi Tempesta (GTA$ 390.000)', cmd = 'comprar 2' },
    { label = 'Coquette D10 (GTA$ 320.000)', cmd = 'comprar 3' },
    { label = 'Grotti Furia (GTA$ 420.000)', cmd = 'comprar 4' },
    { label = 'Truffade Thrax (GTA$ 440.000)', cmd = 'comprar 5' },
    { label = 'Pegassi Zorrusso (GTA$ 360.000)', cmd = 'comprar 6' },
    { label = 'Bravado Banshee (GTA$ 180.000)', cmd = 'comprar 7' },
    { label = 'Carbonizzare (GTA$ 145.000)', cmd = 'comprar 8' },
    { label = 'Comet S2 (GTA$ 210.000)', cmd = 'comprar 9' },
    { label = 'Gauntlet (GTA$ 85.000)', cmd = 'comprar 10' },
}

local garageOptions = {
    { label = 'Slot 1 (compre em /loja)', cmd = 'carro 1' },
}

local onlinePlayers = 1

local function nui(msg)
    if type(SendNUIMessage) == 'function' then pcall(SendNUIMessage, msg) end
end

local function execServer(cmd)
    if cmd and cmd ~= '' then
        TriggerServerEvent('vimp_menu:exec', cmd)
    end
end

local function execClient(cmd)
    if cmd and cmd ~= '' and type(ExecuteCommand) == 'function' then
        pcall(ExecuteCommand, cmd)
    end
end

local function menus()
    return {
        root = {
            title = 'MENU DE INTERACAO',
            items = {
                { label = 'Eventos do Modo Livre', desc = 'Rei do Castelo, Carga, Alvo, Desafios e Contra o Relogio direto no mapa.', submenu = 'freemode' },
                { label = 'Corridas (Modo Historia)', desc = 'Pistas com grid 2x3, NPCs em supercarros, voltas e waypoint do mapa.', submenu = 'races' },
                { label = 'Eventos Sazonais', desc = 'Presente diario, neve real no mapa e temas sazonais.', submenu = 'seasonal' },
                { label = 'Semanais e Perfil', desc = 'Seu GTA$, Nivel, RP, bonus da semana, descontos e ranking.', submenu = 'weekly' },
                { label = 'Garagem e Concessionaria', desc = 'Chame seus veiculos comprados ou compre carros com desconto.', submenu = 'garage' },
                { label = 'Modo PvP e Passivo', desc = 'Alterne entre modo PvP livre e Modo Passivo.', submenu = 'pvp' },
                { label = 'Teleporte ate Amigos', desc = 'Abre o menu rapido para teleportar ate outro jogador online.', action = 'tpmenu' },
                {
                    label = 'Horario do Mundo',
                    desc = 'Muda o horario do servidor inteiro (apenas admins).',
                    options = {
                        { label = 'Dia (12:00)', cmd = 'hora 12' },
                        { label = 'Manha (07:00)', cmd = 'hora 7' },
                        { label = 'Por do Sol (18:00)', cmd = 'hora 18' },
                        { label = 'Noite (23:00)', cmd = 'hora 23' },
                    },
                },
                { label = 'Fechar Menu', desc = 'Fecha o Menu de Interacao.', action = 'close' },
            },
        },
        freemode = {
            title = 'EVENTOS DO MODO LIVRE',
            items = {
                {
                    label = 'Iniciar Evento',
                    desc = 'Use Esquerda/Direita ou < > para escolher e Enter/Clique para iniciar.',
                    options = {
                        { label = 'Rei do Castelo', cmd = 'evento rei' },
                        { label = 'Disputa de Carga', cmd = 'evento carga' },
                        { label = 'Caca ao Alvo', cmd = 'evento alvo' },
                        { label = 'Maior Velocidade', cmd = 'evento velocidade' },
                        { label = 'Direcao Perigosa', cmd = 'evento direcao' },
                        { label = 'Zona Quente', cmd = 'evento combate' },
                        { label = 'Checkpoints', cmd = 'evento checkpoints' },
                    },
                },
                { label = 'Proximo Evento da Rotacao', desc = 'Inicia imediatamente o proximo evento automatico.', cmd = 'evento proximo' },
                { label = 'Encerrar Evento Atual', desc = 'Finaliza o evento do Modo Livre que estiver ativo.', cmd = 'evento parar' },
                { label = 'Iniciar Contra o Relogio', desc = 'Comeca a prova solo do dia (paga GTA$ 50.000 se bater o alvo).', cmd = 'timetrial' },
                { label = 'Ir para Largada (TT)', desc = 'Teleporta para a largada e inicia o Contra o Relogio.', cmd = 'timetrial ir' },
                { label = 'Cancelar Contra o Relogio', desc = 'Cancela a prova Contra o Relogio atual.', cmd = 'timetrial parar' },
            },
        },
        races = {
            title = 'CORRIDAS (MODO HISTORIA)',
            items = {
                {
                    label = 'Abrir Pista',
                    desc = 'Escolha a pista e aperte Enter/Clique para abrir o lobby com NPCs.',
                    options = {
                        { label = 'Vice City Sprint', cmd = 'corrida pista 1' },
                        { label = 'Praia de Vice', cmd = 'corrida pista 2' },
                        { label = 'Leonida Norte', cmd = 'corrida pista 3' },
                    },
                },
                { label = 'Corrida ate Waypoint', desc = 'Cria um sprint da sua posicao ate o ponto marcado no mapa.', cmd = 'corrida wp' },
                { label = 'Entrar na Corrida Aberta', desc = 'Entra no lobby de corrida aberto atualmente.', cmd = 'entrar' },
                { label = 'Iniciar Largada (Host)', desc = 'Alinha o grid com NPCs e inicia a contagem 3-2-1-VAI!', cmd = 'iniciar' },
                {
                    label = 'NPCs no Grid',
                    desc = 'Define quantos pilotos NPC entram na corrida.',
                    options = {
                        { label = 'Auto (6 carros)', cmd = 'corrida npcs auto' },
                        { label = '0 NPCs', cmd = 'corrida npcs 0' },
                        { label = '1 NPC', cmd = 'corrida npcs 1' },
                        { label = '2 NPCs', cmd = 'corrida npcs 2' },
                        { label = '3 NPCs', cmd = 'corrida npcs 3' },
                        { label = '4 NPCs', cmd = 'corrida npcs 4' },
                        { label = '5 NPCs', cmd = 'corrida npcs 5' },
                    },
                },
                {
                    label = 'Numero de Voltas',
                    desc = 'Define quantas voltas terao as proximas corridas.',
                    options = {
                        { label = '1 Volta', cmd = 'corrida voltas 1' },
                        { label = '2 Voltas', cmd = 'corrida voltas 2' },
                        { label = '3 Voltas', cmd = 'corrida voltas 3' },
                        { label = '4 Voltas', cmd = 'corrida voltas 4' },
                        { label = '5 Voltas', cmd = 'corrida voltas 5' },
                    },
                },
                { label = 'Sair da Corrida', desc = 'Abandona o lobby ou a corrida em andamento.', cmd = 'sair' },
                { label = 'Cancelar Corrida (Host)', desc = 'Cancela a corrida atual para todos.', cmd = 'parar' },
            },
        },
        seasonal = {
            title = 'EVENTOS SAZONAIS',
            items = {
                { label = 'Resgatar Presente Diario', desc = 'Coleta seu bonus diario do evento sazonal ativo (GTA$ 30.000 + RP).', cmd = 'presente' },
                { label = 'Neve Real no Mapa', desc = 'Liga ou desliga a neve real no mapa do GTA VI (/neve).', clientCmd = 'neve' },
                { label = 'Status e Colecionaveis', desc = 'Mostra o tema ativo e quantos itens voce ja pegou (X/10).', cmd = 'sazonal' },
                {
                    label = 'Trocar Tema (Admin)',
                    desc = 'Forca um tema sazonal ou volta para automatico (apenas admins).',
                    options = {
                        { label = 'Automatico (Calendario)', cmd = 'sazonal auto' },
                        { label = 'Natal / Fim de Ano', cmd = 'sazonal natal' },
                        { label = 'Halloween', cmd = 'sazonal halloween' },
                        { label = 'Independencia', cmd = 'sazonal independencia' },
                        { label = 'Sao Valentim', cmd = 'sazonal valentim' },
                        { label = 'Desligado', cmd = 'sazonal off' },
                    },
                },
            },
        },
        weekly = {
            title = 'SEMANAIS E PERFIL',
            items = {
                { label = 'Ver Meu Perfil', desc = 'Mostra seu saldo, nivel, RP e estatisticas no chat.', cmd = 'perfil' },
                { label = 'Bonus e Descontos da Semana', desc = 'Lista os multiplicadores e descontos de veiculos ativos.', cmd = 'semana' },
                { label = 'Ranking do Servidor', desc = 'Mostra os 5 melhores jogadores por nivel e GTA$.', cmd = 'ranking' },
                {
                    label = 'Trocar Semana (Admin)',
                    desc = 'Troca a rotacao de bonus semanais (apenas admins).',
                    options = {
                        { label = 'Automatico', cmd = 'semana auto' },
                        { label = 'Sem 1: Modo Livre 2x', cmd = 'semana 1' },
                        { label = 'Sem 2: Velocidade 2x', cmd = 'semana 2' },
                        { label = 'Sem 3: Combate 2x', cmd = 'semana 3' },
                        { label = 'Sem 4: 2x em Tudo', cmd = 'semana 4' },
                    },
                },
            },
        },
        garage = {
            title = 'GARAGEM E CONCESSIONARIA',
            items = {
                { label = 'Chamar da Garagem', desc = 'Escolha seu carro e aperte Enter/Clique para entregar.', options = garageOptions },
                { label = 'Comprar Veiculo', desc = 'Use < > para ver precos e descontos e Enter/Clique para comprar.', options = storeOptions },
                { label = 'Listar Loja no Chat', desc = 'Exibe todos os veiculos e descontos no chat.', cmd = 'loja' },
                { label = 'Listar Garagem no Chat', desc = 'Exibe todos os seus veiculos no chat.', cmd = 'garagem' },
            },
        },
        pvp = {
            title = 'MODO PVP E PASSIVO',
            items = {
                { label = 'Ativar Modo Passivo', desc = 'Ninguem pode te ferir e voce nao fere ninguem.', cmd = 'passive on' },
                { label = 'Desativar Passivo (PvP)', desc = 'Volta para o combate aberto com outros jogadores.', cmd = 'pvp' },
                { label = 'Ver Status PvP', desc = 'Mostra se voce esta em PvP ou Modo Passivo.', cmd = 'pvp status' },
            },
        },
    }
end

local function curFrame()
    return stack[#stack]
end

local function ensureOptIndex(frame, idx)
    frame.opts = frame.opts or {}
    if not frame.opts[idx] then frame.opts[idx] = 1 end
    return frame.opts[idx]
end

local function render(sound)
    if not isOpen or #stack == 0 then
        nui({ type = 'close' })
        return
    end
    local f = curFrame()
    local all = menus()
    local m = all[f.id] or all.root
    if f.sel < 1 then f.sel = #m.items end
    if f.sel > #m.items then f.sel = 1 end

    local payloadItems = {}
    for i, item in ipairs(m.items) do
        local right = nil
        local hasOptions = false
        local optLabel = ''
        if item.submenu then
            right = '>'
        elseif item.options and #item.options > 0 then
            hasOptions = true
            local oi = ensureOptIndex(f, i)
            if oi < 1 then oi = #item.options end
            if oi > #item.options then oi = 1 end
            f.opts[i] = oi
            optLabel = tostring(item.options[oi].label)
            right = '< ' .. optLabel .. ' >'
        end
        payloadItems[#payloadItems + 1] = {
            label = item.label,
            right = right,
            hasOptions = hasOptions,
            optLabel = optLabel,
            desc = item.desc or '',
        }
    end
    nui({
        type = 'render',
        title = m.title,
        index = f.sel,
        total = #m.items,
        players = onlinePlayers,
        items = payloadItems,
        sound = sound,
    })
end

local function closeMenu(sound)
    if not isOpen then return end
    isOpen = false
    lastToggleAt = GetGameTimer()
    stack = {}
    if type(SetNuiFocus) == 'function' then pcall(SetNuiFocus, false, false) end
    if type(SetGameKeyboardBlocked) == 'function' then pcall(SetGameKeyboardBlocked, false) end
    nui({ type = 'close', sound = sound or 'back' })
end

local function stepOption(dir)
    local f = curFrame()
    if not f then return end
    local m = menus()[f.id]
    if not m then return end
    local item = m.items[f.sel]
    if not item or not item.options or #item.options == 0 then return end
    local oi = ensureOptIndex(f, f.sel) + dir
    if oi < 1 then oi = #item.options end
    if oi > #item.options then oi = 1 end
    f.opts[f.sel] = oi
    render('nav')
end

local function activateCurrent()
    local f = curFrame()
    if not f then return end
    local m = menus()[f.id]
    if not m then return end
    local item = m.items[f.sel]
    if not item then return end

    if item.submenu then
        stack[#stack + 1] = { id = item.submenu, sel = 1, opts = {} }
        if item.submenu == 'garage' then TriggerServerEvent('vimp_menu:reqMeta') end
        render('select')
        return
    end
    if item.action == 'close' then
        closeMenu('back')
        return
    end
    if item.action == 'tpmenu' then
        closeMenu('select')
        CreateThread(function()
            Wait(150)
            execClient('tpmenu')
        end)
        return
    end
    if item.clientCmd then
        execClient(item.clientCmd)
        render('select')
        return
    end
    if item.options and #item.options > 0 then
        local oi = ensureOptIndex(f, f.sel)
        local chosen = item.options[oi]
        if chosen and chosen.cmd and chosen.cmd ~= '' then
            execServer(chosen.cmd)
            nui({ type = 'sound', name = 'select' })
            if chosen.cmd:match('^comprar ') then
                SetTimeout(400, function() TriggerServerEvent('vimp_menu:reqMeta') end)
            end
        end
        return
    end
    if item.cmd then
        execServer(item.cmd)
        nui({ type = 'sound', name = 'select' })
    end
end

local function backOrClose()
    if #stack > 1 then
        stack[#stack] = nil
        render('back')
    else
        closeMenu('back')
    end
end

-- Durante a criacao do personagem o menu nao abre.
local creating = false
AddEventHandler('vimp_criador:estado', function(on) creating = on end)

local function openMenu()
    if isOpen or creating then return end
    isOpen = true
    lastToggleAt = GetGameTimer()
    stack = { { id = 'root', sel = 1, opts = {} } }
    TriggerServerEvent('vimp_menu:reqMeta')
    if type(SetNuiFocusKeepInput) == 'function' then pcall(SetNuiFocusKeepInput, false) end
    if type(SetNuiFocus) == 'function' then pcall(SetNuiFocus, true, true) end
    render('select')

    if type(GetGamepadButtons) == 'function' then
        local pok, btn = pcall(GetGamepadButtons)
        lastPad = (pok and type(btn) == 'number') and btn or 0
    else
        lastPad = 0
    end

    CreateThread(function()
        local openedAt = GetGameTimer()
        while isOpen do
            local up, down, left, right, ok, back, escClose = false, false, false, false, false, false, false

            -- Failsafe: Esc fecha mesmo se o WebView2 perder foco de teclado
            if (GetGameTimer() - openedAt) > 250 then
                if (type(IsDisabledRawKeyPressed) == 'function' and IsDisabledRawKeyPressed(VK_ESCAPE))
                    or (type(IsRawKeyPressed) == 'function' and IsRawKeyPressed(VK_ESCAPE)) then
                    escClose = true
                end
            end

            -- Controle (funciona mesmo com foco na NUI)
            if type(GetGamepadButtons) == 'function' then
                local pok, btn = pcall(GetGamepadButtons)
                if pok and type(btn) == 'number' then
                    local pressed = btn & (~lastPad)
                    lastPad = btn
                    if (pressed & PAD_UP)    ~= 0 then up = true end
                    if (pressed & PAD_DOWN)  ~= 0 then down = true end
                    if (pressed & PAD_LEFT)  ~= 0 then left = true end
                    if (pressed & PAD_RIGHT) ~= 0 then right = true end
                    if (pressed & PAD_A)     ~= 0 then ok = true end
                    if (pressed & PAD_B)     ~= 0 then back = true end
                end
            end

            local f = curFrame()
            if escClose then
                closeMenu('back')
            elseif back then
                backOrClose()
            elseif up and f then
                f.sel = f.sel - 1
                render('nav')
            elseif down and f then
                f.sel = f.sel + 1
                render('nav')
            elseif left then
                stepOption(-1)
            elseif right then
                stepOption(1)
            elseif ok then
                activateCurrent()
            end
            Wait(0)
        end
    end)
end

local function toggleMenu()
    local now = GetGameTimer()
    if (now - lastToggleAt) < 250 then return end
    if isOpen then closeMenu('back') else openMenu() end
end

RegisterCommand('interacao', toggleMenu, false)
RegisterKeyMapping('interacao', 'Menu de Interacao (GTA Online)', 'keyboard', 'B')

if type(RegisterNUICallback) == 'function' then
    RegisterNUICallback('action', function(data, cb)
        if type(cb) == 'function' then pcall(cb, { ok = true }) end
        if not isOpen or type(data) ~= 'table' then return end
        local op = data.op
        local f = curFrame()
        if op == 'close' then
            closeMenu('back')
        elseif op == 'back' then
            backOrClose()
        elseif op == 'nav' and f then
            local dir = tonumber(data.dir) or 0
            if dir ~= 0 then
                f.sel = f.sel + dir
                render('nav')
            end
        elseif op == 'opt' and f then
            local idx = tonumber(data.idx)
            if idx and idx >= 1 then f.sel = math.floor(idx) end
            local dir = tonumber(data.dir) or 0
            if dir ~= 0 then stepOption(dir) end
        elseif op == 'activate' then
            activateCurrent()
        elseif op == 'click' and f then
            local idx = tonumber(data.idx)
            if idx and idx >= 1 then
                f.sel = math.floor(idx)
                activateCurrent()
            end
        end
    end)
end

RegisterNetEvent('vimp_menu:meta', function(data)
    if type(data) ~= 'table' then return end
    if type(data.store) == 'table' and #data.store > 0 then storeOptions = data.store end
    if type(data.garage) == 'table' and #data.garage > 0 then
        garageOptions = data.garage
    else
        garageOptions = { { label = 'Garagem vazia (compre em Loja)', cmd = '' } }
    end
    onlinePlayers = tonumber(data.players) or onlinePlayers
    if isOpen then render(nil) end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then
        isOpen = false
        if type(SetNuiFocus) == 'function' then pcall(SetNuiFocus, false, false) end
        if type(SetGameKeyboardBlocked) == 'function' then pcall(SetGameKeyboardBlocked, false) end
        nui({ type = 'close' })
    end
end)
