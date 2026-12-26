# vimp-loadscreen

The server's loading screen, in VI:MP's design: a Vice City sunset, the VI:MP wordmark, the server's name and what
it says of itself, how many players are on, how far the join is (the resources as they start, then the world),
tips and links. It is a loading screen in FiveM's sense (`loadscreen` in its `fxmanifest.lua`): the launcher downloads
it when the player clicks Connect, and the game shows it from its first moment, through the server's checks (a
whitelist, a queue) and while the resources start, until the player is in the world. It then fades out.

```
ensure vimp-loadscreen
ensure oxmysql
...
```

A server starts one loading screen: one that has its own does not start this one. It needs a VI:MP that shows
loading screens (the server, the launcher and the game); an older one does not show it, and its own join screen
shows the join as before.

## Make it yours

Everything is in [`config.lua`](config.lua). After a change, `restart vimp-loadscreen` in the server window: the
players who join after it get it.

| Setting | What it does |
|---|---|
| `Config.Title` | The big title. `nil`: the server's name (`sv_hostname`) |
| `Config.Tagline` | The line under it. `nil`: `sv_projectDesc` (`sets sv_projectDesc "..."` in `server.cfg`) |
| `Config.Background` | A picture of your own behind everything, a file in `html/`. `nil`: VI:MP's sunset |
| `Config.Logo` | Your logo at the top left, a file in `html/`. `nil`: the VI:MP wordmark |
| `Config.Accent` | The colour of the bars and the step being done |
| `Config.Tips` | Tips shown one after the other; `{}` for none |
| `Config.TipSeconds` | How long each tip stays |
| `Config.Links` | Where to find you (Discord, web): `{ label = 'Discord', text = 'discord.gg/...' }` |
| `Config.MinSeconds` | Once the player is in, it stays at least this long |
| `Config.ManualShutdown` | `true`: it stays until a script of yours closes it |
| `Config.MaxSeconds` | It closes after this long whatever happens |

A picture of your own (`Config.Background`, `Config.Logo`) goes in `html/` and is named in `fxmanifest.lua`'s
`files` too, or the players never get it. `sv_hostname`, `tags` (`sets tags "roleplay, english"`) and the player
count come from the server.

## For scripts

With `Config.ManualShutdown = true` the screen stays after the join, for a login or a character menu that is
getting ready behind it. Close it from a client script:

```lua
TriggerEvent('vimp-loadscreen:shutdown')
-- or
exports['vimp-loadscreen']:Shutdown()
```

`exports['vimp-loadscreen']:IsShown()` says whether it still covers the game, and the client event
`vimp-loadscreen:closed` (with why) fires when it goes.

## While it shows

- VI:MP draws none of its own interface over it (the join screen, the player list, the chat, the badge), and the
  game gets no keys, so the player does not walk off behind it. VI:MP's console (F8) still opens.
- If the server refuses the player or the connection drops, it closes at once and VI:MP's join screen says why.
- If its script never closes it, VI:MP does, three minutes after the player is in.
- The game's own sound (the sea, the city) goes on behind it.
- Until its script starts (once the player is in) the page has the server's name, description, tags and players,
  and the server's steps; the tips, the links and a picture of your own come with the script.

`media/cover.webp` is the picture resources.vimp.app shows for this resource (a sample server). It is not in
`files`, so players never download it.

## Licence

GPL-3.0-or-later, like the rest of this repo. The fonts in `html/fonts` are Barlow and Barlow Condensed, under the
SIL Open Font License 1.1 (`OFL-Barlow.txt`, `OFL-BarlowCondensed.txt`).
