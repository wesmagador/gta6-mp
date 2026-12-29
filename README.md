# Cliente online do GTA6 Kaliw

Patches sobre o cliente oficial do [VI:MP](https://github.com/VI-MP/VI-MP) 0.3.9 (GPL-3.0-or-later, commit `20f8e41`). O protocolo, a sincronizacao e a verificacao de arquivos sao os oficiais.

- `0001-hud-kaliw.patch`: painel do servidor, lista de jogadores, nomes, avisos e chat com o visual do painel de FPS do Kaliw, em portugues. `hud_badge=0` e `hud_players=0` no `vimp.ini` ocultam o painel e a lista; as duas opcoes ficam em **Online > HUD** no menu de pausa.
- `0002-parte-do-jogo.patch`: o cliente vira `gta6-online.dll`, uma parte do [jogo compilado](https://github.com/wesmagador/gta6-kaliw), e nao um mod. O jogo diz onde ficam o `vimp.ini` e os registros (`GTA6_ONLINE_DIR`) e qual e a pasta de mods (`GTA6_MODS_DIR`), que continua sendo informada aos servidores que a pedem.

## Compilar

O workflow `hud-kaliw` baixa o codigo oficial, aplica os patches, compila e guarda o `gta6-online.dll` e as imagens de previa. O jogo baixa o arquivo da pagina de releases deste repositorio e confere o SHA-256.

## Limites

- Este cliente nao e o oficial e se identifica com o proprio hash. Um servidor que so aceite arquivos oficiais pode recusar a entrada.
- Ele vale para o VI:MP 0.3.9. Depois de uma atualizacao do VI:MP, precisa ser compilado de novo.

A fonte Archivo usa a licenca SIL Open Font License 1.1, incluida no patch.
