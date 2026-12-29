-- lua5.4 tests/plugins.lua, na raiz do repositorio: o que o jogo de um jogador diz so vale quando o servidor o ve la.
local base='server/resources/'
local function load_(file)
  local W={now=1000000,pos={},speed={},cash={},said={},threads={},h={},cmd={},admin={}}
  local env=setmetatable({},{__index=_G}); W.env=env
  local function on(n,f) if f then W.h[n]=f end end
  env.RegisterNetEvent=on; env.AddEventHandler=on
  env.RegisterCommand=function(n,f) W.cmd[n]=f end
  env.CreateThread=function(f) W.threads[#W.threads+1]=coroutine.create(f) end
  env.Wait=function(ms) coroutine.yield(ms) end
  env.GetGameTimer=function() return W.now end
  env.GetPlayers=function() return {'1','2'} end
  env.GetPlayerName=function(i) return 'P'..tostring(i) end
  env.GetPlayerPed=function(i) return tonumber(i) end
  env.GetVehiclePedIsIn=function(p) return 100+p end
  env.GetEntitySpeed=function(v) return W.speed[v-100] or 0 end
  env.GetEntityCoords=function(p) return W.pos[p] or {x=0.0,y=0.0,z=0.0} end
  env.GetPlayerIdentifierByType=function(i) return 'license:'..i end
  env.IsPlayerAceAllowed=function(i) return W.admin[i]==true end
  env.TriggerClientEvent=function(n,s,a) W.said[#W.said+1]=n..' '..tostring(s)..' '..(type(a)=='table' and a.args and a.args[2] or '') end
  env.TriggerEvent=function(n,s,c,r,cat,why) if n=='vimp_online:reward' then W.cash[s]=(W.cash[s] or 0)+c end end
  env.SetConvar=function()end; env.ExecuteCommand=function()end; env.GetResourceKvpString=function()end; env.SetResourceKvp=function()end
  env.json={encode=function()return'x'end,decode=function()end}; env.print=function()end
  assert(loadfile(base..file,'t',env))()
  local due={}
  function W.run(ms) local till=W.now+ms
    while W.now<till do W.now=W.now+50
      for _,t in ipairs(W.threads) do if coroutine.status(t)=='suspended' and (due[t] or 0)<=W.now then local ok,w=coroutine.resume(t); assert(ok,w); due[t]=W.now+(w or 0) end end end end
  function W.net(src,n,...) env.source=src; W.h[n](...) end
  return W end
local function eq(a,b,m) assert(a==b,(m or '')..': '..tostring(a)..' ~= '..tostring(b)) end
-- corrida: dizer que chegou nao basta
local W=load_('vimp-race/server/main.lua')
W.net(1,'vimp_race:startAtTrigger',1); W.cmd.corrida(1,{'npcs','0'}); W.cmd.iniciar(1); W.run(8000)
W.net(1,'vimp_race:progress',1,6,1,1.0); W.net(1,'vimp_race:hitCp',1,6,1); W.net(1,'vimp_race:hitCp',1,2,1); eq(W.cash[1],nil,'fraude')
local pts={{x=-1303.6,y=819.0},{x=-1371.9,y=786.6},{x=-785.2,y=487.6},{x=-1220.6,y=-125.6},{x=-1293.1,y=-395.3}}
for i,p in ipairs(pts) do W.pos[1]={x=p.x+10,y=p.y,z=3.0}; W.run(1000); W.net(1,'vimp_race:hitCp',1,i+1,1) end
eq(W.cash[1],25000,'corrida limpa')
-- sprint curto paga pouco
W.pos[1]={x=100.0,y=100.0,z=1.0}; W.cmd.corrida(1,{'wp'}); W.net(1,'vimp_race:wpResult',true,100,100,1,200,100,1,''); W.cmd.iniciar(1); W.run(8000)
W.pos[1]={x=200.0,y=100.0,z=1.0}; W.net(1,'vimp_race:hitCp',2,2,1); eq(W.cash[1],25000+1250,'sprint de 100 m')
-- modo livre
W=load_('vimp-freemode/server/main.lua'); W.run(500)
W.cmd.evento(1,{'velocidade'}); W.speed[1]=50.0; W.run(1000); W.net(1,'vimp_fm:score','velocidade',99999); W.net(2,'vimp_fm:score','velocidade',150)
W.cmd.evento(2,{'parar'}); W.run(121000)
local fim; for _,s in ipairs(W.said) do if s:find('FIM') and not fim then fim=s end end; print(fim); assert(fim:find('P1 %(213 km/h%)'),fim); 
W.cmd.evento(2,{'rei'}); assert(W.said[#W.said]:find('Aguarde')); W.admin[2]=true; W.cmd.evento(2,{'checkpoints'})
local b=W.cash[1]; W.net(1,'vimp_fm:cpHit',1); eq(W.cash[1],b,'cp de longe'); W.pos[1]={x=-1618.1,y=398.0,z=3.0}; W.net(1,'vimp_fm:cpHit',1); eq(W.cash[1],b+2500,'cp')
W.cmd.evento(2,{'carga'}); W.pos[1]={x=9999.0,y=1.0,z=1.0}; W.net(1,'vimp_fm:cargoPickup'); W.net(1,'vimp_fm:cargoDeliver'); eq(W.cash[1],b+2500,'carga')
W.cmd.tt(1,{}); W.net(1,'vimp_fm:ttFinish','tt_vice_centro',1); W.net(1,'vimp_fm:ttFinish','tt_costa_vice',1); W.net(1,'vimp_fm:ttFinish','tt_leonida_norte',1); eq(W.cash[1],b+2500,'tt')
-- sazonal
W=load_('vimp-seasonal/server/main.lua'); W.env.source=0; W.cmd.sazonal(0,{'halloween'})
W.net(1,'vimp_seasonal:collect',1); W.net(1,'vimp_seasonal:slasherWin'); eq(W.cash[1],nil,'sazonal de longe')
W.pos[1]={x=-1618.1,y=398.0,z=3.0}; W.net(1,'vimp_seasonal:collect',1); W.net(1,'vimp_seasonal:collect',1); eq(W.cash[1],7500,'coleta')
print('ok')
