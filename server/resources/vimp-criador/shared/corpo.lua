-- As medidas do corpo: o que o jogador escolhe (-5 a 5; altura em % do tamanho normal) e os controles do jogo que cada uma move.
Medidas = {
    { id = 'altura',   nome = 'Altura',   min = 95, max = 112, normal = 100 },
    { id = 'peso',     nome = 'Peso',     min = -5, max = 5,   normal = 0 },
    { id = 'musculos', nome = 'Músculos', min = -5, max = 5,   normal = 0 },
    { id = 'cintura',  nome = 'Cintura',  min = -5, max = 5,   normal = 0 },
    { id = 'quadril',  nome = 'Quadril',  min = -5, max = 5,   normal = 0 },
    { id = 'busto',    nome = 'Busto',    min = -5, max = 5,   normal = 0, so = 'f' },
}

local MOVE = {
    peso = { belly_fat = 0.12, chest_fat = 0.08, love_handles = 0.10, hip_fat = 0.08, thigh_fat = 0.08, butt_fat = 0.08, upper_arm_fat = 0.08,
             calf_fat = 0.06, back_fat = 0.08, neck_fat = 0.08 },
    musculos = { chest_muscle = 0.12, shoulder_muscle = 0.12, biceps = 0.12, triceps = 0.12, back_muscle = 0.10, thigh_muscle = 0.10,
                 calf_muscle = 0.08, forearm_muscle = 0.10, neck_muscle = 0.06 },
    cintura = { belly_round = 0.12, love_handles = 0.06 },
    quadril = { hip_width = 0.12, butt_size = 0.12 },
    busto = { breast_size = 0.12 },
}

-- So numeros inteiros dentro do que cada medida permite; nil se veio outra coisa.
function LerMedidas(dado, sexo)
    if type(dado) ~= 'table' then return nil end
    local corpo = {}
    for _, m in ipairs(Medidas) do
        if not m.so or m.so == sexo then
            local v = math.tointeger(tonumber(dado[m.id] == nil and m.normal or dado[m.id]))
            if not v or v < m.min or v > m.max then return nil end
            corpo[m.id] = v
        end
    end
    return corpo
end

-- Os controles do jogo para essas medidas, e o tamanho.
function Controles(corpo)
    local forma = {}
    for id, move in pairs(MOVE) do
        local v = corpo[id] or 0
        if v ~= 0 then
            for nome, passo in pairs(move) do
                forma[nome] = math.max(-0.7, math.min(0.7, (forma[nome] or 0.0) + v * passo))
            end
        end
    end
    return forma, (corpo.altura or 100) / 100
end
