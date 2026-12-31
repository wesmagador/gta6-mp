# GTA 6 Kaliw - multiplayer (VI:MP 0.3.9)

Servidor dedicado e mod cliente do [VI:MP](https://github.com/VI-MP/VI-MP) para o servidor **`cloud.kaliw.com.br:7757`**, que aparece na lista publica do Americas Launcher (**Mods > Servers for VI:MP**) e em [vimp.app](https://vimp.app).

Servidor e jogadores precisam estar na mesma versao: hoje, a **0.3.9** (estavel). O jogo e a build `1.0.2.1` (Xbox Series).

## Entrar no servidor

**Pelo Americas Launcher (recomendado).** Abra **Mods > Servers for VI:MP**, escolha o runner, escreva seu nome, procure por `Kaliw` e clique em **Join**. O launcher instala e atualiza o mod.

**Na mao.** Com o jogo fechado, copie `vimp.asi`, `ViceHook.dll`, `vimp_stream.dll` e `vimp.ini` de [`dist/`](dist) para a pasta de mods do runner e troque `SeuNome` no `vimp.ini`:

| Runner | Pasta |
|---|---|
| Vodka | `%LOCALAPPDATA%\vodka\mods` |
| Larp / Kaliw | `%LOCALAPPDATA%\larp\mods` |

Se vier do pacote antigo, **apague o `ViMPPlus.asi` e o `ViMPPlus.ini`** dessa pasta: eles eram do VI:MP 0.1.0 e disputam as mesmas teclas.

### Teclas

| Tecla | O que faz |
|---|---|
| `Enter` | Chat |
| `N` (segurar) | Voz, para quem esta perto |
| `Home` ou `/tpamigo` | Menu para teleportar ate outro jogador |
| `F2` / `F3` | Configuracoes / lista de jogadores |
| `G` | Entrar no carro como passageiro |
| `M` | Mapa |
| `/pvp`, `/passive` | Aceitar ou recusar combate |
| `/hora 22` | Muda a hora para todos (so admins) |

O que o `ViMPPlus.asi` fazia agora vem pronto no VI:MP 0.3.9: chat, voz, nomes sobre a cabeca, lista de jogadores e pontos no mapa. O teleporte virou o resource `tp-amigo`, que o servidor envia sozinho; ele saiu do `F4` porque essa tecla abre o menu do ViceHook.

## Servidor

### Linux (Debian 12+, Ubuntu 22.04+)

```bash
git clone https://github.com/wesmagador/gta6-mp.git
bash gta6-mp/server/linux/instalar.sh
```

O script instala em `/opt/vimp`, cria o servico `vimp-server`, guarda a instalacao anterior em `/opt/vimp-backup-<data>` e volta para ela se o servidor novo nao subir. Para atualizar, rode de novo.

```bash
systemctl status vimp-server        # estado
journalctl -u vimp-server -f        # console
systemctl restart vimp-server       # depois de mudar o server.cfg
```

### Windows

Abra [`server/windows/Iniciar_Servidor.bat`](server/windows/Iniciar_Servidor.bat).

### Personagem

O `vimp-online` guarda cada jogador no servidor, pela licenca do jogo: posicao, modelo, roupa, armas, vida, dinheiro, nivel e garagem. Nada disso vem do save da historia nem vai para ele. Fica no `vimp.db`, um registro por jogador, gravado a cada 30 s, a cada compra ou premio e ao sair. Quem entra sem licenca joga, mas nada fica guardado.

Corridas, eventos e colecionaveis so pagam quando o servidor ve o jogador no lugar (`lua5.4 tests/plugins.lua` confere). Um jogador pode pedir um evento com `/evento` quando nao ha outro; parar ou trocar e dos admins.

### Criacao do personagem

Quem entra pela primeira vez, ou ja jogava e ainda nao tem o seu, abre a criacao (`vimp-criador`): sexo, rosto, corpo, cabelo e roupa. O servidor confere a escolha e guarda junto com o perfil. Uma capa cobre o jogo desde a entrada ate a criacao, ou o personagem de quem ja tem o seu, estar na tela. A roupa e as armas mudam no jogo; o rosto, o modelo e as medidas, so no circulo **Mudar personagem** do mapa (E, ou direcional para a direita no controle), que comeca pelo personagem atual e pode ser cancelado. Um admin poe o circulo onde estiver com `/pontopersonagem`, e manda alguem criar do zero com `/refazerpersonagem <id>`. Tudo funciona com teclado, mouse e controle; um DualSense sem Steam so com o cliente do Kaliw que tem o patch 0011. As barbas e a maquiagem do barbeiro so existem nos dois corpos da historia.

As listas de rostos e pecas saem de `tools/criador-dados.py`, com os dados do [Kerosene](https://github.com/ACDevkit/Kerosene) (MIT). `lua5.4 tests/criador.lua` confere o caminho todo com um jogo de mentira.

### Sem mods

O GTA 6 Kaliw desliga os mods dentro do jogo ao entrar num servidor, e os liga de novo na historia; a pasta de mods fica como esta. O servidor nao tira ninguem por causa de mods (`vimp_mods "on"`), por escolha do dono dele.

Se um dia for preciso: com `set vimp_mods "off"`, o servidor tira quem tem um mod carregado no jogo: um programa da pasta de mods, um `.asi` de qualquer lugar, ou o que estiver em `vimp_blocked_files`. Os que so estao na pasta nao contam. `vimp_allowed_files` abre excecoes. O GTA 6 Kaliw ja entra sem os mods. Quem diz o que esta carregado e o jogo do jogador: isso para os mods e menus comuns, nao um cliente alterado de proposito.

Isso e do servidor com [`servidor-kaliw/0001-sem-mods.patch`](servidor-kaliw/0001-sem-mods.patch), montado pelo workflow `servidor-kaliw`. O servidor oficial ignora a linha.

### Lista publica

O `sv_master 1` do [`server.cfg`](server/server.cfg) avisa a lista uma vez por minuto. Ela so mostra o servidor se conseguir alcanca-lo de volta, entao a porta **7757 precisa estar aberta em UDP e em TCP** no roteador e no firewall. O console diz o resultado:

| Linha no console | O que significa |
|---|---|
| `masterlist: listed (verified)` | Esta na lista |
| `masterlist: listed` sem `verified` | A porta TCP 7757 esta fechada para a internet |
| `masterlist: heartbeat failed` | O servidor nao alcancou a lista (internet, DNS ou `curl` ausente) |

Nao volte a usar o `vimp-mux`: com ele, o servidor anunciaria a porta interna 17757, que ninguem alcanca, e todos os jogadores teriam o IP `127.0.0.1`, entao banir um IP baniria todo mundo.

### Virar admin

Entre uma vez no servidor, veja sua license em `/opt/vimp/player-ids.txt` (`/id` no jogo mostra seu numero), copie [`admins.cfg.example`](server/admins.cfg.example) para `admins.cfg` com ela e reinicie.

### Guarde e nao publique

`resources.key`, `server-keys.txt`, `player-ids.txt`, `bans.json`, `vimp.db` e `admins.cfg`, em `/opt/vimp`. O `.gitignore` ja os deixa de fora.

## Pastas

- `dist/` - mod cliente 0.3.9, igual ao da release oficial (so o `vimp.ini` ja aponta para este servidor). `dist/opcional/` tem o Coop4P, o co-op local para jogar offline.
- `server/` - servidor 0.3.9 para Linux e Windows, `server.cfg` e resources. `tp-amigo` e nosso; os outros sao os oficiais, com a tela de carregamento em portugues e os pontos no mapa para todos.
- `coop4p/`, `sdk/` - fonte do Coop4P e headers do ViceHook.
- `vimp-plus/` - fonte do ViMPPlus, legado do VI:MP 0.1.0. O pacote 0.1.0 completo esta no commit `27a964e`.
- `tests/` - `check_pe.py`, que confere os `.asi` e `.dll`.

## Licencas

O VI:MP 0.3.9 e software livre sob a GPL v3 ou posterior ([LICENSE](dist/LICENSE), [avisos](dist/THIRD_PARTY.md)); o codigo-fonte desta versao esta em [VI-MP/VI-MP, tag v0.3.9](https://github.com/VI-MP/VI-MP/tree/v0.3.9). Projeto sem ligacao com a Rockstar Games ou a Take-Two.
