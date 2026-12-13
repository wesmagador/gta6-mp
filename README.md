# ViceMP — GTA 6 PC (`ViceMP.asi` & Servidor UDP)

Mod C++17 para **Grand Theft Auto VI** (`Xbox Series 1.0.2.1`, build `1794606036`) rodando sobre **ViceHook 0.3.2**, com multiplayer online via UDP, chat de texto/voz, eventos no mapa e co-op local (tela única / splitscreen).

## Recursos

- **Multiplayer Online via UDP (`dist/DarnerMPServer.exe` & `dist/vicemp-server-linux`)**:
  - Sincronização de posição, animação, direção, armas e veículos entre jogadores na porta configurada (`7777` padrão).
  - Configurável via [`dist/ViceMP.ini`](dist/ViceMP.ini) (`ServerIP`, `Port`, `PlayerName`, `AutoConnect`, `SyncClock`, `ShowHUD`, `ShowNametags`, `VoiceMode`, `VoicePTTKey`, `VoiceVolume`).
- **Chat em Texto (`T`)**:
  - Integrado ao HUD (`F5`), suporta mensagens e comandos `/corrida`, `/circuito`, `/rei`, `/vel`, `/entrar`, `/tp`.
- **Chat de Voz (8 kHz G.711 μ-law)**:
  - Opções no menu `F8` para **Apertar Botão (PTT)** (com tecla/botão personalizável) ou **Microfone Aberto**, além de indicador `[MIC]` no HUD e sobre os jogadores.
- **Eventos Compartilhados no Mapa**:
  - **Corrida de Rua (5 CP)**, **Corrida Circuito (2 Voltas)**, **Rei da Área (60s)** e **Velocidade Máxima (45s)** com lobby (`Y` para entrar), contagem regressiva, beacons 3D, placar ao vivo e pódio.
- **Menu `F8` em 2 Abas (`Online & Eventos` | `Co-op Local`)**:
  - Aba 1 (`Online & Eventos`): conexão UDP (`F6`), modo/tecla/volume de voz, eventos e HUD (`F5`).
  - Aba 2 (`Co-op Local`): 2º jogador local (Jason/Lucia inverso ao P1) com modos `Tela Unica (Cam P1)`, `Tela Unica (Cam Dupla)`, `Split Horizontal (COD)` ou `Split Vertical` via captura DXGI Desktop Duplication.

## Instalação Rápida (Cliente)

1. Coloque o `ViceHook.dll` (v0.3.2) na pasta `mods` do seu runner (Larp / Vodka / Darner).
2. Copie [`dist/ViceMP.asi`](dist/ViceMP.asi) e [`dist/ViceMP.ini`](dist/ViceMP.ini) para a pasta `mods` (ou execute `dist\Instalar_ViceMP_LarpAMD.bat`).
3. Inicie o GTA VI e pressione **`F8`** para abrir o menu do ViceMP (`F6` conecta/desconecta, `F5` alterna o HUD, `T` abre o chat).

## Servidor Dedicado (Windows e Linux)

- **Windows**: execute `dist\DarnerMPServer.exe` (ou `dist\Iniciar_Servidor.bat`).
- **Linux x86_64 (Debian / Proxmox LXC)**: utilize o binário estático [`dist/vicemp-server-linux`](dist/vicemp-server-linux):

```bash
chmod +x vicemp-server-linux
./vicemp-server-linux 7757 "ViceMP GTA 6 Server"
```

Para deploy automatizado no Linux via SSH, veja [`deploy_linux.ps1`](deploy_linux.ps1).

## Compilação

Requer **Zig C++** configurado em [`build.bat`](build.bat):

```bat
build.bat
```

## Estrutura do Projeto

- `src/` — Código-fonte C++17 do cliente (`client.cpp`), servidor (`server.cpp`) e protocolo UDP (`protocol.h`).
- `sdk/` — Headers e import library do ViceHook 0.3.2 (`natives.h`, `main.h`, `types.h`, `nativecaller.h`, `ViceHook.def`, `libViceHook.a`).
- `dist/` — Binários compilados (`ViceMP.asi`, `DarnerMPServer.exe`, `vicemp-server-linux`), configuração padrão (`ViceMP.ini`) e scripts auxiliares.
- `tests/` — Testes do servidor UDP (`test_server.py`) e verificação de PE x64 (`check_pe.py`).
- `build.bat` — Script de compilação usando Zig C++.
