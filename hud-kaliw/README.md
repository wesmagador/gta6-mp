# HUD Kaliw para o VI:MP

Patch sobre o cliente oficial do [VI:MP](https://github.com/VI-MP/VI-MP) 0.3.9 (GPL-3.0, commit `20f8e41`). Muda so a aparencia e acrescenta duas opcoes. O protocolo, a sincronizacao e a verificacao de arquivos sao os oficiais.

- Painel do servidor, lista de jogadores, nomes, avisos e chat com o visual do painel de FPS do Kaliw, em portugues.
- `hud_badge=0` no `vimp.ini` oculta o painel do servidor (embaixo). `hud_players=0` oculta a lista de jogadores (em cima). As duas valem com o jogo aberto e aparecem em **Online > HUD** no menu de pausa do Kaliw.

## Compilar

O workflow `hud-kaliw` baixa o codigo oficial, aplica o patch, compila e publica o `vimp.asi` e as imagens de previa como artefatos.

## Instalar

Com o jogo fechado, guarde o `vimp.asi` compilado em uma pasta sua e aponte para ele em `%APPDATA%\ViMP\config.ini`:

```ini
[vimp]
asi = C:\caminho\hud-kaliw\vimp.asi
```

Nao substitua o `vimp.asi` da pasta do VI:MP: o launcher confere os arquivos oficiais. Para voltar ao HUD original, apague a linha `asi`.

## Limites

- Este cliente nao e o oficial e se identifica com o proprio hash. Um servidor que so aceite arquivos oficiais pode recusar a entrada.
- Ele vale para o VI:MP 0.3.9. Depois de uma atualizacao do VI:MP, compile de novo ou apague a linha `asi`.

A fonte Archivo usa a licenca SIL Open Font License 1.1, incluida no patch.
