# Third-party material

## GTA VI NativeDB (CC BY 4.0)

`data/natives-1794606036.json` is the GTA VI NativeDB from
[ScriptHook VI](https://github.com/modpapi/scripthook-vi) (`nativedb/db/1794606036/native_table_full.json`,
commit `505c54a`), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)
(`data/LICENSE-nativedb`). It is included unchanged.

`sdk/inc/natives.h` and `src/native_table.inc` (the console's and tracer's name table) are adapted
from it: `tools/gen_natives.py` turns each entry into a C++ wrapper and a table row.
Names, ids, argument types and confidence come from that database; ViceHook binds each id to its
handler in the running game itself.

The licence covers only the rights its contributors hold in the database. It grants nothing over
GTA VI or other Rockstar Games / Take-Two material or trademarks.

No code from ScriptHook VI is used. `docs/SPAWNING.md` cites findings from its documentation, marked
*(SHVI)* there.

## MinHook (BSD 2-Clause)

ViceHook links [MinHook](https://github.com/TsudaKageyu/minhook) v1.3.3 by Tsuda Kageyu, fetched at
build time. Copyright (C) 2009-2017 Tsuda Kageyu. BSD 2-Clause licence; see its `LICENSE.txt`.

## Game

ViceHook contains no game code, data or assets. It needs your own dump of the game and
[VIctory](https://github.com/trustno1-coder/VIctory-NVIDIA) to run it. GTA VI is a trademark of
Take-Two Interactive. This project is not affiliated with Rockstar Games, Take-Two, the VIctory
authors, or the authors of Script Hook V.
