# Cliente online do GTA6 Kaliw

Patches sobre o cliente oficial do [VI:MP](https://github.com/VI-MP/VI-MP) 0.3.9 (GPL-3.0-or-later, commit `20f8e41`). O protocolo, a sincronizacao e a verificacao de arquivos sao os oficiais.

- `0001-hud-kaliw.patch`: painel do servidor, lista de jogadores, nomes, avisos e chat com o visual do painel de FPS do Kaliw, em portugues. `hud_badge=0` e `hud_players=0` no `vimp.ini` ocultam o painel e a lista; as duas opcoes ficam em **Online > HUD** no menu de pausa.
- `0002-parte-do-jogo.patch`: o cliente vira `gta6-online.dll`, uma parte do [jogo compilado](https://github.com/wesmagador/gta6-kaliw), e nao um mod. O jogo diz onde ficam o `vimp.ini` e os registros (`GTA6_ONLINE_DIR`) e qual e a pasta de mods (`GTA6_MODS_DIR`), que continua sendo informada aos servidores que a pedem.
- `0003-entrar-sem-reiniciar.patch`: entrar e sair de um servidor com o jogo aberto (`client/session.h`). O jogo carrega o cliente quando o jogador escolhe um servidor, separa os saves da historia, comeca um mundo novo e, na saida, continua a historia do ultimo salvamento. Usa as funcoes do proprio jogo para isso, com os nomes publicados por [rage.tools](https://github.com/ragetools/vi-natives).
- `0004-lista-abaixo-dos-numeros.patch`: a lista de jogadores fica abaixo do painel de FPS do jogo quando os dois estao no canto superior direito. O jogo informa ate onde o painel vai (`gta6_figures_bottom`).
- `0005-visual-do-hud-e-cantos.patch`: painel do servidor, lista de jogadores, nomes e avisos no visual do HUD do jogo (fonte Outfit). O painel e a lista aparecem quando o jogador pede o HUD do jogo (`gta6_hud_asked`, controle ou teclado) e somem depois de 8 segundos; `players_key` (F3) nao existe mais. Cada um fica no canto escolhido no jogo (`gta6_online_hud`), um depois do outro e depois do painel de FPS (`gta6_figures_place`, `gta6_figures_extent`). Os scripts do servidor leem `vimp_client_hud_up`, `vimp_client_hud_corner` e `vimp_client_hud_area` com `GetConvar`. Sem paginas, o menu de pausa nao ganha a entrada VI:MP.
- `0006-um-dinheiro-e-sem-prologo.patch`: o dinheiro do jogo (o da historia) nao aparece num servidor, so o do servidor; `setr vimp_game_money on` o traz de volta, e os scripts leem `vimp_client_hud_money`. Ao entrar, o prologo da historia acaba assim que o mundo novo esta de pe, e o jogo deixa a imagem preta (`gta6_online_covered`) ate o jogador estar no ponto de entrada do servidor, no maximo 25 segundos.
- `0009-tela-de-entrada.patch`: a tela de entrar num servidor (conectando, baixando recursos, iniciando, recusado) cobre a imagem inteira no visual da tela de preparacao dos shaders do jogo (fonte Archivo), em portugues, com a contagem dos arquivos. Ela fica ate o jogador estar no ponto de entrada, no lugar da imagem preta do 0006.
- `0010-mods-desligados.patch`: um mod que o jogo desligou para entrar no servidor continua no processo, mas nada dele roda. O jogo diz os nomes (`KALIW_MODS_ASIDE`), e o cliente informa esses arquivos ao servidor como presentes, e nao como carregados. Um mod ligado continua informado como carregado.
- `0011-controle-nas-paginas.patch`: as telas do servidor (`GetGamepadButtons`, `GetGamepadAxes`) recebem o controle como o jogo o le, tambem um DualSense, que nao e do tipo que o ViceHook enxerga. Enquanto uma tela tem o teclado, o controle inteiro fica com ela; com `SetGameKeyboardBlocked`, so as setas, A e B.
- `0012-menu-de-pausa.patch`: com o cliente dentro do jogo, o menu de pausa deixa de ter um segundo "Sair do jogo" (o do proprio jogo fica), e o portugues inteiro diz "Desconectar", nao "Desligar".
- `0013-sem-pagina-de-entrada.patch`: a pagina de carregamento de um servidor (`loadscreen`, como a do `vimp-loadscreen`) so chegava com os recursos quase prontos e piscava no lugar da tela do 0009. Ela nao abre mais; a tela do jogo fica do inicio ao fim.

## Compilar

O workflow `hud-kaliw` baixa o codigo oficial, aplica os patches, compila e guarda o `gta6-online.dll` e as imagens de previa. O workflow `guardar-cliente` deixa o resultado no branch `claude/cliente-online`, de onde a compilacao do jogo baixa o arquivo e confere o SHA-256. Nao apague esse branch.

## Limites

- Este cliente nao e o oficial e se identifica com o proprio hash. Um servidor que so aceite arquivos oficiais pode recusar a entrada.
- Ele vale para o VI:MP 0.3.9. Depois de uma atualizacao do VI:MP, precisa ser compilado de novo.

As fontes Archivo e Outfit usam a licenca SIL Open Font License 1.1, incluida nos patches.
