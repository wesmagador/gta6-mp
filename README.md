# GTA 6 PC Multiplayer (`vimp.asi` + `ViMPPlus.asi` + `Coop4P.asi` + Servidor)

Pacote completo para jogar **Grand Theft Auto VI** (`Xbox Series 1.0.2.1`, build `1794606036`) online pelo **Vodka / Larp** usando **VI:MP** + **`ViMPPlus.asi`** (Chat de texto `T`, Chat de voz `Y`, Menu de Teleporte `F4`, Tag fixa na cabeça) + **`Coop4P.asi`** (co-op local com *standby automático* online) e o **servidor dedicado Linux/Windows** (`vimp-server` + `vimp-mux` + `tp-amigo`).

---

## 1. O que vem neste repositório

### Cliente (`dist/` — pronto para copiar para a pasta `mods\`)
- [`dist/vimp.asi`](dist/vimp.asi) — Cliente oficial **VI:MP 0.1.0** (sincronização de jogadores, veículos, animações, armas e lista `F3`).
- [`dist/vimp.ini`](dist/vimp.ini) — Configuração já otimizada para usar com o `ViMPPlus.asi` (`tags=0`, `delay_ms=160`, `teleport_m=15`, `freeroam=1`, servidor `cloud.kaliw.com.br:7757`).
- [`dist/ViceHook.dll`](dist/ViceHook.dll) — Loader de scripts `.asi` para GTA VI.
- [`dist/ViMPPlus.asi`](dist/ViMPPlus.asi) — Extensão C++17 na **mesma porta UDP `7757`**:
  - **Menu Online & Configurações (`F3`)**: substitui a alternância simples do VI:MP por um painel interativo em tempo real com **Modo Online (`ATIVO`/`DESATIVADO`)**, ocultar/mostrar **HUD Players (Topo Dir.)**, ocultar/mostrar **HUD Servidor (Baixo Esq.)**, tags na cabeça, alcance das tags (`50..500 m`), chat, modo de voz (**PTT `[Y]`**, **Mic Aberto** ou **Desligado**), escala da UI e ajustes salvos direto no `vimp.ini` / `ViMPPlus.ini`.
  - **Chat em Texto (`T`)**: envia e recebe mensagens em tempo real no canto inferior esquerdo.
  - **Chat de Voz (`Y` ou Mic Aberto)**: áudio `8 kHz G.711 μ-law` via `winmm.dll` com indicador verde `VOZ ATIVA` e tag `[VOZ]` sobre quem está falando.
  - **Menu de Teleporte (`F4`)**: lista todos os jogadores online com distância (`m`/`km`) e status (`[CARRO]` / `[A PE]`) para teleportar até quem você escolher (levando seu carro junto se estiver dirigindo).
  - **Tag Fixa na Cabeça (60 FPS)**: projeção nativa (`GET_SCREEN_COORD_FROM_WORLD_COORD`) para o nome não sumir da cabeça do amigo.
- [`dist/Coop4P.asi`](dist/Coop4P.asi) + [`dist/Coop4P.ini`](dist/Coop4P.ini) — Mod de **Co-op Local para até 4 jogadores** com **standby automático**:
  - Ao detectar `vimp.asi` carregado, entra em standby seguro automaticamente para não conflitar ou causar crashes no modo online — **não precisa remover da pasta `mods`**.
  - Quando iniciar o jogo offline (sem `vimp.asi`), funciona normalmente apertando `F8`.

### Servidor (`server/` — Linux e Windows)
- [`server/linux/vimp-server`](server/linux/vimp-server) e [`server/windows/vimp-server.exe`](server/windows/vimp-server.exe) — Servidor dedicado **VI:MP 0.1.0**.
- [`server/vimp-mux.c`](server/vimp-mux.c) e binário Linux [`server/linux/vimp-mux`](server/linux/vimp-mux) — Multiplexador UDP/TCP na porta `7757`: encaminha o tráfego do `vimp-server` (em `127.0.0.1:17757`) e faz relay dos pacotes `"VMP+"` (**Chat `T`**, **Voz `Y`** e **Roster `F4`**) sem precisar abrir nenhuma porta extra.
- [`server/resources/tp-amigo/`](server/resources/tp-amigo) — Resource Lua carregado pelo servidor (`ensure tp-amigo` no [`server/server.cfg`](server/server.cfg)) que adiciona:
  - **Dia e noite sincronizados** para todos os jogadores + comando `/hora <0-23>`.
  - **Marcadores (blips)** dos jogadores no mapa + fallback `/tpamigo`.
  - **Correção anti-flutuar** para carros remotos e **bloqueio de pulos automáticos** ao correr.
  - **Suavização de áudio do motor/rodas** para quem está de carona em alta velocidade.
  - **Escudo anti-crash no assento do motorista (`seat -1`)** ao dividir carro com outro jogador.

---

## 2. Instalação no Jogo (Cliente — Vodka / Larp)

1. Abra a pasta `mods` do seu runner (`Win + R`):
   - **Vodka:** `%LOCALAPPDATA%\larp\mods`
   - **Larp-AMD:** `%LOCALAPPDATA%\CNF-Larp-AMD\mods`
   - **Larp Community:** `%LOCALAPPDATA%\CNF-Larp-Community\mods`
2. Copie **todos os arquivos da pasta [`dist/`](dist)** para dentro da sua pasta `mods\`:
   - `ViceHook.dll`
   - `vimp.asi`
   - `vimp.ini`
   - `ViMPPlus.asi`
   - `Coop4P.asi` *(opcional, para manter co-op local instalado sem conflito)*
   - `Coop4P.ini` *(opcional)*
3. Abra o `vimp.ini` que ficou na pasta `mods\` e troque `SeuNome` pelo seu apelido:
   ```ini
   [vimp]
   server=cloud.kaliw.com.br:7757
   name=SeuNome
   tags=0
   delay_ms=160
   teleport_m=15
   freeroam=1
   ```
   *(Se quiser conectar em outro servidor, troque `server=` para `<IP-DO-SERVIDOR>:7757`.)*
4. Inicie o GTA VI pelo Vodka/Larp normalmente. Ao entrar no jogo aparecerá a faixa **`VI:MP`** verde no canto inferior esquerdo e a notificação do **`ViMP+`**.

---

## 3. Controles no Jogo

| Tecla / Comando | Função |
|---|---|
| **`T`** | Abre o **Chat em Texto** (`Enter` envia, `ESC` cancela) |
| **`Y`** *(segurar)* | **Chat de Voz** (*Push-to-Talk*, ou use **Mic Aberto** pelo menu `F3`) |
| **`F3`** | Abre o **`MENU ONLINE VI:MP [F3]`** *(ativar/desativar Online, ocultar/mostrar HUD Players e HUD Servidor, voz, tags e opções do `vimp.ini`)* |
| **`F4`** | Abre o menu **`TELEPORTE PARA JOGADOR [F4]`** (`Setas` escolhem, `Enter` teleporta, `F4`/`ESC` fecha) |
| **`/hora <0-23>`** | Altera o horário (dia/noite) sincronizado para todos no servidor *(ex.: `/hora 12` ou `/hora 22`)* |
| **`F8`** | Abre o menu do **Coop4P** quando jogando **offline** *(em standby automático se `vimp.asi` estiver na pasta)* |

---

## 4. Como Rodar o Servidor

### Opção A — Linux (Debian / Ubuntu / Container LXC — Completo com Chat `T` e Voz `Y`)

1. Copie a pasta `server/` para `/opt/vimp`:
   ```bash
   mkdir -p /opt/vimp
   cp -r server/linux/vimp-server server/linux/vimp-mux server/vimp-mux.c server/server.cfg server/resources /opt/vimp/
   chmod +x /opt/vimp/vimp-server /opt/vimp/vimp-mux
   ```
   *(Opcional: se quiser recompilar o `vimp-mux` na sua máquina Linux:)*
   ```bash
   gcc -O2 -pthread -Wall -o /opt/vimp/vimp-mux /opt/vimp/vimp-mux.c
   ```
2. Instale os serviços `systemd` incluídos em [`server/linux/`](server/linux):
   ```bash
   cp server/linux/vimp-server.service server/linux/vimp-mux.service /etc/systemd/system/
   systemctl daemon-reload
   systemctl enable --now vimp-server.service
   systemctl enable --now vimp-mux.service
   ```
3. Verifique se os dois serviços estão rodando nas portas `17757` (interno) e `7757` (público):
   ```bash
   systemctl status vimp-server.service vimp-mux.service --no-pager
   ss -tulnp | grep -E '7757|17757'
   ```
4. No roteador/firewall do servidor, abra a porta **`7757` (UDP e TCP)**.

> **Configurações do servidor ([`server/linux/vimp-server.service`](server/linux/vimp-server.service)):**
> - `--bind 127.0.0.1:17757`: fica atrás do `vimp-mux` (que escuta `0.0.0.0:7757` UDP + TCP).
> - `--range 2500`: distância de sincronização de `2,5 km`.
> - `--spawn -4085.8,-2375.9,26.8`: ponto inicial único para quem entra com `freeroam=1`.

### Opção B — Windows

Para rodar rapidamente no seu próprio PC Windows:
1. Abra [`server/windows/Iniciar_Servidor.bat`](server/windows/Iniciar_Servidor.bat) (ou execute `vimp-server.exe` pelo terminal):
   ```bat
   vimp-server.exe --bind 0.0.0.0:7757 --max 32 --range 2500 --spawn -4085.8,-2375.9,26.8 --name "VI:MP GTA 6 Server" --cfg ..\server.cfg --resources ..\resources
   ```
2. Libere **UDP e TCP `7757`** no Firewall do Windows e no roteador.

*(Obs.: no Windows, o `vimp-server.exe` roda o multiplayer completo + scripts `tp-amigo` — dia/noite, blips, anti-flutuar, anti-pulo, som do carona e anti-crash de assento. O `vimp-mux` para Chat `T`/Voz `Y` é nativo de Linux.)*

---

## 5. Como Compilar os Mods C++ (`ViMPPlus.asi` e `Coop4P.asi`)

Ambos usam **Zig C++** e os headers de [`sdk/`](sdk):
- **ViMPPlus**: execute [`vimp-plus/build.bat`](vimp-plus/build.bat) (fonte em [`vimp-plus/src/vimp_plus.cpp`](vimp-plus/src/vimp_plus.cpp)).
- **Coop4P**: execute [`coop4p/build.bat`](coop4p/build.bat) (fonte em [`coop4p/src/coop4p.cpp`](coop4p/src/coop4p.cpp)).

---

## 6. Estrutura do Repositório

- `dist/` — Arquivos prontos para o cliente (`vimp.asi`, `ViMPPlus.asi`, `Coop4P.asi`, `Coop4P.ini`, `vimp.ini`, `ViceHook.dll`, licenças).
- `server/` — Servidor Linux (`vimp-server`, `vimp-mux`, `.service`), Windows (`vimp-server.exe`, `vimp.exe`, `vimp-bot.exe`, `Iniciar_Servidor.bat`), código do multiplexador (`vimp-mux.c`), `server.cfg` e `resources/` (`tp-amigo`, `hello`, `pma-test`).
- `vimp-plus/` — Projeto C++17 do `ViMPPlus.asi`.
- `coop4p/` — Projeto C++17 do `Coop4P.asi`.
- `sdk/` — Headers e `.def` do ViceHook 0.3.2.
- `tests/` — Script `check_pe.py` para validar os binários `.asi`/`.dll`.
