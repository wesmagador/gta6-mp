# GTA 6 PC Multiplayer (`ViMPPlus.asi` + `Coop4P.asi` + `ViceMP`)

Pacote completo para jogar **Grand Theft Auto VI** (`Xbox Series 1.0.2.1`, build `1794606036`) online com **VI:MP** + **`ViMPPlus.asi`** (Chat de texto `T`, Voz `Y`, Menu de Teleporte `F4`, Tag fixa na cabeça) e co-op local com **`Coop4P.asi` + `Coop4P.ini`** (com modo *standby automático* quando estiver online), além do mod clássico **`ViceMP.asi`**.

---

## 1. Pacote Recomendado: `ViMPPlus.asi` + `Coop4P.asi` (Vodka / Larp)

### O que cada mod adiciona
- **[`dist/ViMPPlus.asi`](dist/ViMPPlus.asi)** — Complemento em C++17 para o VI:MP usando a **mesma porta UDP (`7757`)**:
  - **Chat em Texto (`T`)**: caixa de chat no canto inferior esquerdo para conversar em tempo real com os jogadores conectados.
  - **Chat de Voz Push-to-Talk (`Y`)**: segure `Y` para falar pelo microfone (`8 kHz G.711 μ-law` via `winmm.dll`) com indicador verde `VOZ ATIVA [Y]` e aviso de quem está falando.
  - **Menu de Teleporte com Lista de Jogadores (`F4`)**: abre o menu mostrando todos os jogadores online, distância (`m`/`km`) e status (`[CARRO]` / `[A PE]`), permitindo ir direto até quem você escolher (levando seu carro junto se estiver dirigindo).
  - **Tag Fixa na Cabeça (60 FPS)**: projeção nativa via `GET_SCREEN_COORD_FROM_WORLD_COORD` para o nome e distância nunca sumirem da cabeça do amigo (incluindo indicador `[VOZ]` ao falar).
- **[`dist/Coop4P.asi`](dist/Coop4P.asi) + [`dist/Coop4P.ini`](dist/Coop4P.ini)** — Mod de **Co-op Local para até 4 jogadores** com **standby automático**:
  - Detecta automaticamente se `vimp.asi` está carregado ao abrir o jogo e entra em modo standby seguro (não cria peds extras nem câmera compartilhada), evitando conflitos e crashes no multiplayer sem você precisar remover ou mover arquivos da pasta `mods`.
  - Quando iniciar o jogo offline (sem `vimp.asi`), funciona normalmente apertando `F8`.

---

## 2. Como Instalar no Jogo (Cliente — Vodka / Larp)

### Passo 1 — Localize sua pasta `mods`
Abra o Explorador de Arquivos (`Win + R`) e cole o caminho conforme o runner que você usa:
- **Vodka (padrão):** `%LOCALAPPDATA%\larp\mods`
- **Larp-AMD:** `%LOCALAPPDATA%\CNF-Larp-AMD\mods`
- **Larp Community:** `%LOCALAPPDATA%\CNF-Larp-Community\mods`

### Passo 2 — Copie os arquivos para a pasta `mods`
Garanta que sua pasta `mods` tenha os arquivos do VI:MP e adicione os arquivos deste repositório (`dist/`):
1. Arquivos base do VI:MP (`ViceHook.dll`, `vimp.asi` e `vimp.ini`).
2. Copie [`dist/ViMPPlus.asi`](dist/ViMPPlus.asi) para dentro da pasta `mods\`.
3. *(Opcional, se quiser manter Co-op Local instalado)* Copie [`dist/Coop4P.asi`](dist/Coop4P.asi) e [`dist/Coop4P.ini`](dist/Coop4P.ini) para dentro da pasta `mods\`.

### Passo 3 — Configure o `vimp.ini`
Use como modelo [`dist/vimp.ini.example`](dist/vimp.ini.example) ou ajuste estas linhas no seu `vimp.ini` (na pasta `mods\`):

```ini
[vimp]
server=cloud.kaliw.com.br:7757
name=SeuNome
tags=0
delay_ms=160
teleport_m=15
freeroam=1
```

- `tags=0`: desativa a tag antiga do `vimp.asi` para não duplicar em cima da tag fixa de 60 FPS do `ViMPPlus.asi`.
- `delay_ms=160` e `teleport_m=15`: suaviza corrida/movimentação dos jogadores remotos.
- `freeroam=1`: todos nascem no ponto de spawn configurado no servidor (e sem polícia do modo história).

---

## 3. Controles no Jogo

| Tecla / Comando | Função |
|---|---|
| **`T`** | Abre o chat em texto (`Enter` envia, `ESC` cancela) |
| **`Y`** *(segurar)* | Chat de voz (*Push-to-Talk*) |
| **`F4`** | Abre o menu `TELEPORTE PARA JOGADOR [F4]` (`Setas` escolhem, `Enter` teleporta, `F4`/`ESC` fecha) |
| **`F3`** | Mostra/oculta a lista de jogadores do VI:MP |
| **`/hora <0-23>`** | *(Com script `tp-amigo`)* Altera o horário (dia/noite) sincronizado para todos os jogadores |
| **`F8`** | Abre o menu do `Coop4P.asi` quando jogando **offline** (em standby automático quando `vimp.asi` estiver carregado) |

---

## 4. Configuração do Servidor (`vimp-mux` + resource `tp-amigo`)

Os arquivos do servidor ficam em [`vimp-plus/server/`](vimp-plus/server):
- **[`vimp-plus/server/vimp-mux.c`](vimp-plus/server/vimp-mux.c)**: multiplexador UDP/TCP na porta pública `7757` que encaminha o tráfego normal do VI:MP para `127.0.0.1:17757` e faz relay dos pacotes `"VMP+"` (Chat `T`, Voz `Y` e Roster do `F4`) sem precisar abrir nenhuma porta extra no roteador/firewall.
- **[`vimp-plus/server/resources/tp-amigo`](vimp-plus/server/resources/tp-amigo)**: resource Lua que adiciona:
  - Relógio global sincronizado (dia e noite iguais para todos + `/hora <0-23>`).
  - Marcadores (blips) dos jogadores no mapa + teleporte `/tpamigo`.
  - Correção anti-flutuar para veículos remotos e bloqueio de pulos automáticos em corrida.
  - Suavização de velocidade/áudio do motor para quem está de carona em alta velocidade.
  - Proteção anti-crash na troca/disputa do banco do motorista (`seat -1`).

### Subindo no Linux (Debian / Ubuntu / LXC)

```bash
# 1. Compile o multiplexador
gcc -O2 -pthread -Wall -o /opt/vimp/vimp-mux vimp-plus/server/vimp-mux.c

# 2. Copie o resource tp-amigo para /opt/vimp/resources/tp-amigo e adicione no server.cfg:
#    ensure tp-amigo

# 3. Rode o vimp-server em localhost:17757 com raio ampliado e spawn unico:
/opt/vimp/vimp-server --bind 127.0.0.1:17757 --max 32 --range 2500 --spawn -4085.8,-2375.9,26.8 --name "VI:MP GTA 6 Server" --cfg /opt/vimp/server.cfg --resources /opt/vimp/resources

# 4. Inicie o multiplexador na porta 7757:
/opt/vimp/vimp-mux
```

---

## 5. Compilação dos Projetos (`ViMPPlus.asi` e `Coop4P.asi`)

Ambos usam **Zig C++** configurado nos scripts `build.bat`:
- `ViMPPlus.asi`: execute `vimp-plus\build.bat` (fonte em [`vimp-plus/src/vimp_plus.cpp`](vimp-plus/src/vimp_plus.cpp)).
- `Coop4P.asi`: execute `coop4p\build.bat` (fonte em [`coop4p/src/coop4p.cpp`](coop4p/src/coop4p.cpp)).

---

## 6. Versão Clássica Standalone: `ViceMP.asi`

Também mantida neste repositório a versão original independente do ViceMP:
- **Cliente + Servidor UDP próprios** (`src/client.cpp`, `src/server.cpp`, `src/protocol.h`), binários [`dist/ViceMP.asi`](dist/ViceMP.asi), [`dist/DarnerMPServer.exe`](dist/DarnerMPServer.exe) e [`dist/vicemp-server-linux`](dist/vicemp-server-linux), e configuração [`dist/ViceMP.ini`](dist/ViceMP.ini).
- Menu `F8` em 2 abas (`Online & Eventos` com corridas/eventos no mapa, chat `T`, voz PTT/open-mic | `Co-op Local` com Splitscreen estilo COD MW 2019).
- Instalação rápida standalone: copie `ViceHook.dll`, [`dist/ViceMP.asi`](dist/ViceMP.asi) e [`dist/ViceMP.ini`](dist/ViceMP.ini) para a pasta `mods` do seu runner (ou execute `dist\Instalar_ViceMP_LarpAMD.bat`).
