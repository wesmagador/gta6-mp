-- lua5.4 tests/criador.lua, na raiz do repositorio: a criacao do personagem do comeco ao fim, com um servidor e um jogo de mentira.
local RES = 'server/resources/'
local agora = 0
local threads, handlers = {}, { sv = {}, cl = {} }
local S = { kvp = {}, bucket = {}, dropped = {}, prints = {}, state = { ['vimp-criador'] = 'started', ['vimp-online'] = 'started' }, lic = 'license:abc', cur = nil }
-- O jogo: modelo, o que veste, e o que ele aceita.
local G = { model = 0x6B13B6B43F959856, outfit = {}, state = 0, refsState = 0, dead = false, sem = {}, rolls = 0, focus = false, nui = nil,
            pos = { x = 10.0, y = 20.0, z = 3.0 }, freeze = false, shape = nil, quebrado = false }
local function joaat(s) local h = 0 for c in s:lower():gmatch('.') do h = (h + c:byte()) & 0xFFFFFFFF h = (h + (h << 10)) & 0xFFFFFFFF h = h ~ (h >> 6) end
  h = (h + (h << 3)) & 0xFFFFFFFF h = h ~ (h >> 11) return (h + (h << 15)) & 0xFFFFFFFF end
local HEAD, TS, PANT, HAIR = joaat('heads'), joaat('tshirts'), joaat('pants'), joaat('hair')
local function copy(v) if type(v) ~= 'table' then return v end local t = {} for k, x in pairs(v) do t[k] = copy(x) end return t end
local function fire(side, name, src, ...)
  for _, h in ipairs(handlers[side][name] or {}) do
    local a = table.pack(...)
    local co = coroutine.create(function() h.env.source = src h.f(table.unpack(a, 1, a.n)) end)
    threads[#threads + 1] = { co = co, at = 0, env = h.env }
  end
end
local ENTRA = {}
local function base(side, res)
  local env = setmetatable({}, { __index = function(_, k) return _G[k] end })
  local function on(n, f) if f then handlers[side][n] = handlers[side][n] or {} table.insert(handlers[side][n], { f = f, env = env, res = res }) end end
  env.RegisterNetEvent, env.AddEventHandler = on, on
  env.TriggerEvent = function(n, ...) fire(side, n, 0, ...) end
  env.CreateThread = function(f) threads[#threads + 1] = { co = coroutine.create(f), at = 0, env = env } end
  env.Wait = function(ms) coroutine.yield(ms or 0) end
  env.GetGameTimer = function() return agora end
  env.GetHashKey = joaat
  env.GetCurrentResourceName = function() return res end
  env.RegisterCommand = function(n, f) ENTRA[n] = f end
  env.print = function(...) S.prints[#S.prints + 1] = table.concat({ ... }, ' ') end
  return env
end
local function sv(res, files)
  local env = base('sv', res)
  env.GetPlayers = function() return { '1' } end
  env.GetPlayerName = function(i) return tonumber(i) == 1 and not S.dropped[1] and 'P1' or nil end
  env.GetPlayerPed = function() return 7 end
  env.GetEntityCoords = function() return copy(G.pos) end
  env.GetEntityHeading = function() return 0.0 end
  env.GetEntityHealth = function() return 180 end
  env.GetEntityModel = function() return G.model end
  env.GetPlayerIdentifierByType = function() return S.lic end
  env.IsPlayerAceAllowed = function() return S.admin == true end
  env.GetResourceState = function(r) return S.state[r] or 'missing' end
  env.SetPlayerRoutingBucket = function(i, b) S.bucket[i] = b end
  env.DropPlayer = function(i, why) S.dropped[i] = why end
  env.TriggerClientEvent = function(n, _, ...) fire('cl', n, 0, ...) end
  env.GetResourceKvpString = function(k) return S.kvp[k] end
  env.SetResourceKvp = function(k, v) S.kvp[k] = v end
  env.StartFindKvp = function() S.find = {} for k in pairs(S.kvp) do if k:find('^perfil:') then table.insert(S.find, k) end end return 1 end
  env.FindKvp = function() return table.remove(S.find) end
  env.EndFindKvp = function() end
  -- (Guarda copias: basta para ver o que ficou.)
  env.json = { encode = function(v) S.n = (S.n or 0) + 1 S['j' .. S.n] = copy(v) return 'j' .. S.n end, decode = function(k) return copy(S[k]) end }
  for _, f in ipairs(files) do assert(loadfile(RES .. f, 't', env))() end
  return env
end
local function roll(model)
  G.rolls = G.rolls + 1
  G.outfit = { { hash = 1000 + G.rolls, variant = 1, category = HEAD }, { hash = 2, variant = 3, category = TS }, { hash = 4, variant = 5, category = PANT },
               { hash = 6, variant = 0, category = HAIR } }
  G.refs = ('%x/%d'):format(model, G.rolls)
end
roll(G.model)
local function cl(res, files)
  local env = base('cl', res)
  env.PlayerPedId = function() return 7 end
  env.PlayerId = function() return 0 end
  env.GetPlayerServerId = function() return 1 end
  env.GetPlayerFromServerId = function(i) return i == 1 and 0 or -1 end
  env.GetPlayerPed = function() return 7 end
  env.GetIsLoadingScreenActive = function() return false end
  env.IsScreenFadedIn = function() return true end
  env.IsEntityDead = function() return G.dead end
  env.IsPedInAnyVehicle = function() return false end
  env.GetEntityCoords = function() return copy(G.pos) end
  env.GetEntityHeading = function() return 1.0 end
  env.GetEntityHealth = function() return 180 end
  env.SetEntityHealth = function() end
  env.SetEntityHeading = function() end
  env.SetEntityCoords = function(_, x, y, z) G.pos = { x = x, y = y, z = z } end
  env.RequestCollisionAtCoord = function() end
  env.GetGroundZFor_3dCoord = function() return true, 2.0 end
  env.GetEntityModel = function() return G.model end
  env.GetCurrentPedWeapon = function() return false, 0 end
  env.HasPedGotWeapon = function() return true end
  env.GiveWeaponToPed = function(_, w) G.gave = w return true end
  env.FreezeEntityPosition = function(_, f) G.freeze = f end
  env.SetEntityInvincible = function(_, f) G.inv = f end
  env.TriggerServerEvent = function(n, ...) fire('sv', n, 1, ...) end
  env.SendNUIMessage = function(m) if res ~= 'vimp-criador' then return end if m.type == 'capa' then G.capa = m.on elseif m.type == 'ponto' then G.perto = m.on else G.nui = m end end
  env.SetNuiFocus = function(f) G.focus = f end
  env.SetNuiFocusKeepInput = function() end
  env.RegisterNUICallback = function(_, f) G.cb = f end
  env.GetGamepadButtons = function() return G.pad end
  env.RegisterKeyMapping, env.IsPauseMenuActive, env.IsNuiFocused = function() end, function() return false end, function() return G.focus end
  env.GetConvar, env.IsControlJustPressed = function(_, d) return d end, function() return false end
  env.GetGamepadAxes = function() if G.pad then return table.unpack(G.axes or { 0, 0, 0, 0 }) end end
  env.CreateWorldMarker = function() G.marca = (G.marca or 0) + 1 return G.marca end
  env.DeleteWorldMarker = function() G.marca = G.marca - 1 return true end
  env.SetPlayerModel = function(_, m) if G.state == 1 then return false end G.state, G.next, G.doneAt = 1, math.tointeger(tonumber(m)), agora + 600 return true end
  env.GetPlayerModelChangeState = function() return G.state end
  env.GetPlayerOutfit = function() return copy(G.seen or G.outfit) end
  env.GetPlayerOutfitRefs = function() return G.refs end
  env.SetPlayerOutfitRefs = function(r) assert(r:match('^(%x+)/') == ('%x'):format(G.model), 'refs de outro modelo') G.wantRefs, G.refsState, G.refsAt = r, 1, agora + 500 return true end
  env.GetPlayerOutfitRefsState = function() return G.refsState end
  env.SetPlayerOutfit = function(items, vars) local o, cat = {}, {} for _, p in ipairs(G.outfit) do cat[p.hash] = p.category end
    for i, h in ipairs(items) do o[i] = { hash = h, variant = vars[i], category = cat[h] or (G.cats or {})[h] or 0 } end G.outfit = o G.dressed = (G.dressed or 0) + 1 return true end
  env.SetPlayerOutfitPiece = function(h, v, tira)
    if tira then for i, p in ipairs(G.outfit) do if p.hash == h then table.remove(G.outfit, i) return true end end return false, 'expected one worn item' end
    if G.sem[h] then return false, 'unknown item' end
    if G.carga then return false, 'busy' end
    if G.demora then G.carga = { h, v, agora + G.demora, G.demora > 8000 } return true end
    return env.entra(h, v) end
  env.entra = function(h, v)
    local cat = (G.cats or {})[h] or TS
    for i, p in ipairs(G.outfit) do if p.category == cat then table.remove(G.outfit, i) break end end
    table.insert(G.outfit, { hash = h, variant = v, category = cat }) return true end
  env.RebuildPlayerOutfit = function() return true end
  env.SetPedBodyShape = function(_, f) G.shape = f return true end
  env.SetPedBodyScale = function(_, s) G.scale = s return true end
  env.ResetPedBody = function() G.shape = nil end
  env.vector3 = function(x, y, z) return { x = x, y = y, z = z } end
  env.CreateCameraWithParams = function() G.cam = true return 5 end
  for _, n in ipairs({ 'SetCamActive', 'SetCamCoord', 'PointCamAtCoord', 'SetCamFov' }) do env[n] = function() end end
  env.RenderScriptCams = function(on) G.render = on end
  env.DestroyCam = function() G.cam = false end
  for _, f in ipairs(files) do assert(loadfile(RES .. f, 't', env))() end
  return env
end
local ambiente
local function run(ms)
  local ate = agora + ms
  while agora < ate do
    agora = agora + 50
    if G.state == 1 and agora >= G.doneAt then if G.quebrado then G.state = -1 else G.state, G.model = 2, G.next roll(G.model) end end
    if G.refsState == 1 and agora >= G.refsAt then G.refsState = 2 G.outfit[1].hash = 1000 + tonumber(G.wantRefs:match('/(%d+)')) G.refs = G.wantRefs end
    if G.carga and agora >= math.min(G.carga[3], G.carga[3] - G.demora + 8000) then local c = G.carga G.carga = nil if not c[4] then ambiente.entra(c[1], c[2]) end end
    if agora % 1000 == 0 then G.seen = copy(G.outfit) end
    for i = #threads, 1, -1 do if coroutine.status(threads[i].co) == 'dead' then table.remove(threads, i) end end
    for i = 1, #threads do
      local t = threads[i]
      if t.at <= agora and coroutine.status(t.co) == 'suspended' then
        local ok, w = coroutine.resume(t.co)
        if not ok then error(debug.traceback(t.co, w), 0) end
        t.at = agora + (tonumber(w) or 0)
      end
    end
  end
end
local function eq(a, b, m) if a ~= b then error((m or '') .. ': ' .. tostring(a) .. ' ~= ' .. tostring(b), 2) end end
local function op(o, a) G.cb({ op = o, a = a }, function() end) end
local function perfil() local k = S.kvp['perfil:license:abc'] return k and S[k] end
local function linha(id) for i, l in ipairs(G.nui.linhas) do if l.id == id then return l, i end end end
local function vai(id) local _, i = linha(id) assert(i, 'sem a linha ' .. id) op('linha', i) end
local function cabeca() for _, p in ipairs(G.outfit) do if p.category == HEAD then return p.hash end end end
local function erros() for _, p in ipairs(S.prints) do assert(not p:find('attempt') and not p:find('%[criador%] camera'), p) end end

local function liga()
  threads, handlers = {}, { sv = {}, cl = {} }
  sv('vimp-criador', { 'vimp-criador/shared/rostos.lua', 'vimp-criador/shared/corpo.lua', 'vimp-criador/server/ponto.lua', 'vimp-criador/server/main.lua' })
  sv('vimp-online', { 'vimp-online/server/main.lua' })
end
local function entra()
  G.nui, G.capa = nil, true
  ambiente = cl('vimp-criador', { 'vimp-criador/shared/rostos.lua', 'vimp-criador/shared/corpo.lua', 'vimp-criador/client/catalogo.lua', 'vimp-criador/client/main.lua' })
  return cl('vimp-online', { 'vimp-online/client/main.lua' })
end

-- Quem ja jogava antes disto, com dinheiro e lugar guardados, cria o seu.
S.j0 = { name = 'P1', cash = 777, rp = 0, level = 3, garage = {}, stats = {}, char = { x = 500.0, y = 600.0, z = 5.0, h = 90, health = 150, model = '0x6B13B6B43F959856', clothes = { { 9, 9 } }, weapons = { 55 } } }
S.kvp['perfil:license:abc'], S.kvp['vimp_online_moved_v2'] = 'j0', '1'
liga() entra() run(5000) assert(G.capa and G.focus and not G.nui, 'coberto ate a criacao') run(9000)
assert(not G.capa, 'a capa sai') assert(G.nui and G.nui.type == 'tela', 'a criacao nao abriu') assert(G.focus and G.freeze and G.inv and G.cam and G.render)
eq(S.bucket[1], 5001, 'dimensao') assert(not perfil().char.criado) run(6000)
eq(G.model, math.tointeger(tonumber('0xB46A7A512AEC747B')), 'primeiro rosto')
-- Pelo controle: as setas, o analogico (que repete enquanto seguro), as etapas e girar. O que ja vinha apertado nao conta.
local function pad(b, ms, x, y) G.pad, G.axes = b, { x or 0, y or 0, 0, 0 } run(ms or 100) G.pad, G.axes = 0, nil run(100) end
G.pad = 0 run(100) assert(not G.nui.pad) pad(0x0002) eq(G.nui.sel, 2, 'seta') assert(G.nui.pad, 'mostra os botoes') pad(0, 100, 0, 1.0) eq(G.nui.sel, 1, 'analogico')
pad(0, 100, 0.2, -0.3) eq(G.nui.sel, 1, 'solto') pad(0x0200) eq(G.nui.passo, 2, 'R1') vai('altura') assert(not G.nui.pad, 'teclado') pad(0, 1000, 1.0) assert(linha('altura').v >= 104, 'segurar repete')
pad(0x0004, 1200) eq(linha('altura').v >= 95, true) vai('altura') while linha('altura').v < 100 do op('dir') end while linha('altura').v > 100 do op('esq') end
pad(0x2000) eq(G.nui.passo, 1, 'circulo volta') pad(0x1000) eq(G.nui.passo, 2, 'X continua') pad(0x0100) eq(G.nui.passo, 1, 'L1') G.pad = nil run(100)
-- Rosto, variacao e volta a variacao vista: o mesmo rosto.
vai('rosto') op('dir') run(9000) local primeiro = cabeca()
vai('variacao') op('dir') run(12000) assert(cabeca() ~= primeiro, 'variacao nova') op('esq') run(6000) eq(cabeca(), primeiro, 'a mesma pessoa')
-- Mulher; corpo; uma roupa que este corpo nao tem e pulada.
vai('sexo') op('dir') run(9000) assert(linha('variacao')) op('passo', 2) assert(linha('busto')) vai('altura') op('dir') op('dir') run(500) eq(G.scale, 1.02, 'altura')
vai('peso') for _ = 1, 9 do op('dir') end run(500) eq(linha('peso').v, 5, 'limite') assert(G.shape.belly_fat > 0.5)
local cat = {} assert(loadfile(RES .. 'vimp-criador/client/catalogo.lua', 't', cat))()
G.cats = {} for _, p in ipairs(cat.Catalogo.f.baixo) do G.cats[p[1]] = PANT end for _, p in ipairs(cat.Catalogo.f.cabelo) do G.cats[p[1]] = HAIR end
G.sem[cat.Catalogo.f.cima[1][1]], G.sem[cat.Catalogo.f.cima[2][1]] = true, true
op('passo', 4) vai('cima') op('dir') run(6000) eq(linha('cima').valor, cat.Catalogo.f.cima[3][2], 'pula o que nao serve')
-- O jogo devagar: a peca que demora fica escolhida, a que nunca chega tambem, com um aviso; o outro lado nao muda sozinho.
local function veste(h) for _, p in ipairs(G.outfit) do if p.hash == h then return true end end end
G.demora = 7000 op('dir') run(12000) eq(linha('cima').valor, cat.Catalogo.f.cima[4][2], 'a lenta fica') assert(veste(cat.Catalogo.f.cima[4][1])) eq(linha('baixo').valor, 'Como veio')
G.demora = 60000 op('dir') run(26000) eq(linha('cima').valor, cat.Catalogo.f.cima[5][2], 'a escolha nao anda') assert(G.nui.alerta and G.nui.ajuda:find('demorou') and not G.nui.ocupado) assert(veste(cat.Catalogo.f.cima[4][1]))
G.demora = nil op('esq') run(4000) op('dir') run(6000) eq(linha('cima').valor, cat.Catalogo.f.cima[5][2], 'e serve depois') assert(veste(cat.Catalogo.f.cima[5][1]) and not veste(cat.Catalogo.f.cima[4][1]))
-- Nenhum cabelo da lista serve neste rosto: a linha some e nada trava.
for _, p in ipairs(cat.Catalogo.f.cabelo) do G.sem[p[1]] = true end
op('passo', 3) assert(not linha('barba') and not linha('maquiagem')) vai('cabelo') op('dir') run(6000) assert(not linha('cabelo'), 'cabelo some') assert(G.nui.ajuda:find('Corte'))
-- O menu B nao fecha nem confirma nada; confirmar grava.
op('passo', 5) vai('criar') local cara, modelo = cabeca(), G.model op('ok') run(1800) assert(G.nui.type == 'fecha' and G.capa and G.focus, 'coberto ate chegar') run(13200) assert(not G.capa)
assert(G.nui.type == 'fecha' and not G.focus and not G.freeze and not G.inv and not G.render) eq(S.bucket[1], 0, 'volta ao mundo')
local p = perfil() assert(p.char.criado, 'nao gravou') eq(p.cash, 777, 'dinheiro') eq(p.char.criado.fixas[1][1], cara, 'o rosto') eq(p.char.criado.corpo.altura, 102)
eq(math.tointeger(tonumber(p.char.model)), modelo) run(8000) eq(G.pos.x, 500.0, 'volta para onde estava') eq(G.gave, 55, 'armas')
-- Criado: nao cria outra vez, nem troca de rosto ou modelo pelo que o jogo diz.
fire('sv', 'vimp_criador:criar', 1, { sexo = 'm', rosto = 1, corpo = {}, pecas = { { 1, 1, HEAD } } }) fire('sv', 'vimp_online:look', 1, { { 666, 0, HEAD }, { 77, 0, TS } }, {}) run(1000)
fire('sv', 'playerDropped', 1) run(100) p = perfil() eq(p.char.criado.fixas[1][1], cara) eq(p.char.clothes[1][1], cara, 'rosto na roupa') eq(#p.char.clothes, 2) eq(p.char.clothes[2][1], 77, 'roupa muda')
-- Volta outro dia: sem criacao, com o mesmo corpo, e coberto ate ele estar pronto.
G.model = 0x6B13B6B43F959856 roll(G.model) G.shape, G.scale = nil, nil liga() entra() run(6000) assert(G.capa) run(19000) assert(not G.capa and not G.focus)
eq(G.nui and G.nui.type, nil, 'nao abre de novo') eq(G.model, modelo, 'modelo') eq(cabeca(), cara, 'mesmo rosto') eq(G.scale, 1.02, 'medidas')
-- Morreu e o jogo devolveu o corpo dele: o personagem volta, e a roupa do outro nao foi guardada.
run(12000) local antes = perfil().char.clothes G.dead = true G.model = 0x6B13B6B43F959856 roll(G.model) run(3000) G.dead = false run(30000) eq(G.model, modelo, 'depois de morrer') eq(cabeca(), cara)
fire('sv', 'playerDropped', 1) run(100) eq(math.tointeger(tonumber(perfil().char.model)), modelo) eq(perfil().char.clothes[1][1], cara)
-- No ponto do mapa: so la, a pe; cancelar deixa tudo como estava, salvar troca.
liga() entra() run(25000) local P = { x = -4081.6, y = -2340.6, z = 26.6 } run(2000) assert(not G.perto) fire('sv', 'vimp_criador:mudar', 1) run(500) assert(not G.focus, 'longe do ponto')
G.pos = { x = P.x + 0.5, y = P.y, z = P.z } run(1000) assert(G.perto and G.marca == 1, 'circulo') G.pad = 0 run(200) G.pad = 0x0008 run(300) G.pad = nil run(1000)
assert(G.nui.type == 'tela' and G.nui.titulo:find('Mude') and G.focus and not G.capa) eq(S.bucket[1], 5001) eq(G.model, modelo) eq(cabeca(), cara, 'comeca pelo dele') op('passo', 2) eq(linha('altura').v, 102, 'as medidas dele')
op('passo', 1) vai('variacao') op('dir') run(12000) assert(cabeca() ~= cara) vai('sair') eq(linha('sair').nome, 'Cancelar e ficar como estava') op('ok') run(100) assert(G.capa) run(12000)
assert(not S.dropped[1] and not G.capa and not G.focus and G.nui.type == 'fecha') eq(S.bucket[1], 0) eq(cabeca(), cara, 'volta o rosto') eq(perfil().char.criado.fixas[1][1], cara)
run(4000) ENTRA.mudarpersonagem() run(1000) eq(G.nui.type, 'tela', 'de novo, pelo teclado') vai('variacao') op('dir') run(12000) cara = cabeca() op('passo', 5) vai('criar') op('ok') run(15000)
eq(perfil().char.criado.fixas[1][1], cara, 'trocou') eq(cabeca(), cara) eq(perfil().cash, 777) assert(not G.focus and not G.capa) eq(G.pos.x, P.x + 0.5, 'fica no ponto') modelo = G.model
fire('sv', 'playerDropped', 1) run(100)
-- Refazer do zero: so um admin.
liga() entra() run(20000) ENTRA.refazerpersonagem(1, { '1' }) run(500) assert(perfil().char.criado) S.admin = true ENTRA.refazerpersonagem(1, { '1' }) run(9000)
assert(not perfil().char.criado and G.nui.type == 'tela', 'refaz') op('passo', 1) vai('sair') op('ok') run(200) assert(S.dropped[1], 'sair') S.dropped = {}
-- Um pedido torto nao grava; um jogo que nao troca de corpo nao prende ninguem.
S.admin = false liga() entra() run(9000) for _, d in ipairs({ 5, { sexo = 'x' }, { sexo = 'm', rosto = 999 }, { sexo = 'm', rosto = 1, corpo = { altura = 500 } }, { sexo = 'm', rosto = 1, corpo = {}, pecas = {} } }) do
  fire('sv', 'vimp_criador:criar', 1, d) end run(200) assert(not perfil().char.criado, 'recusa')
G.model = 0x6B13B6B43F959856 roll(G.model) G.quebrado, G.nui = true, nil liga() entra() run(60000) assert(G.nui.type == 'fecha' and not G.focus) eq(S.bucket[1], 0) assert(not perfil().char.criado)
-- Sem o resource, tudo como antes.
G.quebrado, S.state['vimp-criador'], G.nui = false, 'stopped', nil liga() cl('vimp-online', { 'vimp-online/client/main.lua' }) run(15000) eq(G.nui, nil)
erros()
print('ok')
