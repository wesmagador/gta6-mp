@echo off
set "RUNFILE=C:\Users\Wesley\AppData\Local\CNF-Larp-AMD\mods\ViceConsole.run"
(
  echo # reload %DATE% %TIME%
  echo reload
) > "%RUNFILE%"
echo Comando 'reload' enviado para o ViceHook via ViceConsole.run!
timeout /t 2 > NUL
