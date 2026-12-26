-- playerblips: hands Config.Global to VI:MP. The blips themselves are drawn by every player's game while this
-- resource runs; stopping it takes them away (and turns the global ones off). A server older than
-- VimpSetGlobalBlips only shows the players in range.
if VimpSetGlobalBlips then
	VimpSetGlobalBlips(Config.Global == true)
end
