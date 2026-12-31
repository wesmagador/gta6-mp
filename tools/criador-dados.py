#!/usr/bin/env python3
"""Escreve shared/rostos.lua e client/catalogo.lua do resource vimp-criador.

Uso: python3 tools/criador-dados.py <pasta do Kerosene>

Os nomes, hashes e corpos vem do Kerosene (MIT, Copyright (c) ACDevkit, https://github.com/ACDevkit/Kerosene):
src/wardrobe_catalog.inc e src/ped_bodies.inc.
"""
import json, re, sys
from pathlib import Path

src = Path(sys.argv[1]) / 'src'
out = Path(__file__).resolve().parent.parent / 'server/resources/vimp-criador'
CREDITO = ('-- Gerado por tools/criador-dados.py; nao mude a mao. Dados do jogo reunidos pelo Kerosene (MIT,\n'
           '-- Copyright (c) ACDevkit, https://github.com/ACDevkit/Kerosene).\n')

# Rostos: pessoas adultas da rua, uma lista por sexo. Fora: nudez, banho, crianca, estudante, doente, morador de rua.
FORA = re.compile(r'nud|swim|sexy|twerk|sugar|junkie|homeless|hospital|revealing|tweaker|vagrant|unstable|weird|swinger|bigshot|'
                  r'plasticsurgery|gay|scuba|motocross|teen|school|student|kid|child|promoter|addict|raver|criminal|mudpark|'
                  r'beachpop|watersports|snowbird|dodos|flushers|myways|shopkeeper|beach_00')
CORES = {
    'Ash Blonde': 'Loiro acinzentado', 'Black-Blonde Ombré': 'Ombré preto e loiro', 'Bleach Blonde Balayage': 'Balayage loiro descolorido',
    'Bleach Blonde Highlights': 'Mechas loiro descolorido', 'Blonde-Brown Ombré': 'Ombré loiro e castanho', 'Brown Ash': 'Castanho acinzentado',
    'Brown Balayage': 'Balayage castanho', 'Brown with Blonde Highlights': 'Castanho com mechas loiras', 'Chestnut Brown': 'Castanho avermelhado',
    'Copper Blonde': 'Loiro acobreado', 'Copper Brown Highlights': 'Mechas castanho acobreado', 'Dark Blonde': 'Loiro escuro',
    'Dark Brown Balayage': 'Balayage castanho escuro', 'Dark Strawberry Blonde': 'Loiro morango escuro', 'Denim Blue': 'Azul jeans',
    'Extra Light Blonde': 'Loiro claríssimo', 'Golden Bleach Blonde': 'Loiro descolorido dourado', 'Golden Blonde': 'Loiro dourado',
    'Green': 'Verde', 'Intense Bleach Blonde': 'Loiro descolorido intenso', 'Intense Brown Highlights': 'Mechas castanho intenso',
    'Intense Light Blonde': 'Loiro claro intenso', 'Intense Orange': 'Laranja intenso', 'Intense Red': 'Vermelho intenso',
    'Light Blonde': 'Loiro claro', 'Light Brown': 'Castanho claro', 'Light Copper Blonde': 'Loiro acobreado claro', 'Lilac Blue': 'Azul lilás',
    'Medium Bleach Blonde': 'Loiro descolorido médio', 'Muted Ash Blonde': 'Loiro acinzentado suave', 'Muted Platinum Rose': 'Platinado rosado',
    'Pale Brown': 'Castanho pálido', 'Pastel Lilac': 'Lilás pastel', 'Pastel Peach Blonde': 'Loiro pêssego pastel', 'Pink': 'Rosa',
    'Platinum Blonde': 'Loiro platinado', 'Rose Gold Blonde': 'Loiro ouro rosado', 'Strawberry Blonde': 'Loiro morango',
    'Vivid Copper Brown': 'Castanho acobreado vivo', 'Warm Dark Blonde': 'Loiro escuro quente',
}
LIMITE = {'jovem': 16, 'adulto': 24, 'maduro': 8, 'forte': 4}


def chave(nome):
    """A chave de 64 bits de um modelo: a primeira metade do MurmurHash3 x64 128 do nome."""
    M, c1, c2 = (1 << 64) - 1, 0x87c37b91114253d5, 0x4cf5ad432745937f
    rotl = lambda x, r: ((x << r) | (x >> (64 - r))) & M

    def fmix(k):
        for c in (0xff51afd7ed558ccd, 0xc4ceb9fe1a85ec53):
            k = (k ^ k >> 33) * c & M
        return k ^ k >> 33

    d = nome.lower().encode()
    h1 = h2 = 0
    fim = len(d) // 16 * 16
    for i in range(0, fim, 16):
        k1, k2 = int.from_bytes(d[i:i + 8], 'little'), int.from_bytes(d[i + 8:i + 16], 'little')
        h1 = ((rotl(h1 ^ rotl(k1 * c1 & M, 31) * c2 & M, 27) + h2) * 5 + 0x52dce729) & M
        h2 = ((rotl(h2 ^ rotl(k2 * c2 & M, 33) * c1 & M, 31) + h1) * 5 + 0x38495ab5) & M
    h2 ^= rotl(int.from_bytes(d[fim + 8:], 'little') * c2 & M, 33) * c1 & M
    h1 ^= rotl(int.from_bytes(d[fim:fim + 8], 'little') * c1 & M, 31) * c2 & M
    h1, h2 = h1 ^ len(d), h2 ^ len(d)
    h1 = (h1 + h2) & M
    h2 = (h2 + h1) & M
    return (fmix(h1) + fmix(h2)) & M


assert chave('player_story000_00') == 0x6B13B6B43F959856


def espalha(lista, n):
    return lista if len(lista) <= n else [lista[i * len(lista) // n] for i in range(n)]


corpos = re.findall(r"'(\w)', \d+\},\s+// (\S+)", (src / 'ped_bodies.inc').read_text())
rostos = {}
for sexo in 'mf':
    grupos = {k: [] for k in LIMITE}
    for corpo, nome in sorted(corpos, key=lambda c: c[1]):
        m = re.match(rf'a_{sexo}_([mxoy])_', nome)
        if not m or FORA.search(nome) or corpo not in (sexo, sexo.upper()):
            continue
        grupo = 'forte' if corpo.isupper() else {'y': 'jovem', 'o': 'maduro'}.get(m[1], 'adulto')
        grupos[grupo].append(nome)
    rostos[sexo] = [(g, n) for g, ns in grupos.items() for n in espalha(ns, LIMITE[g])]
    # Os dois da historia tem corpo proprio, com as barbas e a maquiagem do barbeiro.
    rostos[sexo].append(('historia', 'player_story000_01' if sexo == 'm' else 'player_story000_00'))

linhas = [CREDITO, '-- { grupo, modelo, chave }. A ordem e o numero que o jogador ve; o servidor so aceita um destes.\n', 'Rostos = {\n']
for sexo, lista in rostos.items():
    linhas.append(f'    {sexo} = {{\n' + ''.join(f"        {{ '{g}', '{n}', '0x{chave(n):016X}' }},\n" for g, n in lista) + '    },\n')
linhas.append('}\n')
(out / 'shared/rostos.lua').write_text(''.join(linhas))

# Catalogo.
s = (src / 'wardrobe_catalog.inc').read_text()


def bloco(nome):
    i = s.index(nome)
    return s[i:s.index('\n};', i)]


textos = [json.loads(x) for x in re.findall(r'^\s+("(?:[^"\\]|\\.)*"),', bloco('kStr[] = {'), re.M)]
cats = [m[0] for m in re.findall(r'\{"([^"]+)", (\d)', bloco('kCats[] = {'))]
itens = [tuple(int(x.rstrip('u'), 0) for x in m) for m in
         re.findall(r'\{(0x[0-9A-F]+u?), (\d+), (\d+), (\d+), (\d+), (\d+), (\d+)\}', bloco('kItems[] = {'))]
LINHAS = {
    'cabelo': (['Hairstyles'], 80), 'cor': (['Hair Color'], 40), 'barba': (['Facial Hair'], 40), 'maquiagem': (['Makeup'], 40),
    'cima': (['T-Shirts & Tops', 'Shirts', 'Sweatshirts', 'Hoodies'], 60), 'jaqueta': (['Jackets & Coats'], 40),
    'baixo': (['Pants', 'Shorts', 'Skirts'], 60), 'calcado': (['Shoes'], 50), 'chapeu': (['Hats & Caps'], 40),
    'oculos': (['Glasses'], 30),
}
linhas = [CREDITO, '-- { hash, nome no jogo }, por sexo: so pecas que nao dependem da historia, uma cor de cada.\n', 'Catalogo = {\n']
for sexo, genero in (('m', 1), ('f', 2)):
    linhas.append(f'    {sexo} = {{\n')
    for linha, (nomes, n) in LINHAS.items():
        vistos, lista = set(), []
        for nome in nomes:
            deste = []
            for hash_, cat, txt, _, g, flags, _ in itens:
                if cats[cat] != nome or g not in (0, genero) or flags or textos[txt] in vistos:
                    continue
                vistos.add(textos[txt])
                deste.append((hash_, textos[txt]))
            lista.append(deste)
        total = sum(map(len, lista)) or 1
        escolha = [x for deste in lista for x in espalha(deste, max(1, round(n * len(deste) / total)) if deste and total > n else len(deste))]
        if not escolha:
            continue
        linhas.append(f'        {linha} = {{\n' + ''.join('            { 0x%08X, %s },\n' % (h, json.dumps(t, ensure_ascii=False)) for h, t in ((h, CORES.get(t, t) if linha == 'cor' else t) for h, t in escolha)) + '        },\n')
    linhas.append('    },\n')
linhas.append('}\n')
(out / 'client/catalogo.lua').write_text(''.join(linhas))
for sexo in rostos:
    print(sexo, len(rostos[sexo]), 'rostos')
