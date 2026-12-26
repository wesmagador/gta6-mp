fx_version 'cerulean'
game 'common'
lua54 'yes'
description 'Voice chat for every player: proximity voice, push to talk, and its HUD'

-- VI:MP carries voice (microphone, Opus, the server's relay, FiveM's Mumble natives) but has no voice chat of its
-- own: this resource is it. While it runs, every player is heard by those within voice_range and sees the voice HUD.
-- Stop it and no player's microphone opens. pma-voice (or a voice resource of your own) can take its place.
-- docs/VOICE.md in VI-MP/VI-MP.
client_script 'client.lua'
