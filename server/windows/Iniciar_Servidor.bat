@echo off
rem Servidor VI:MP no Windows. Libere a porta 7757 em UDP e TCP no firewall e no roteador.
cd /d "%~dp0"
if not exist ..\admins.cfg copy ..\admins.cfg.example ..\admins.cfg >nul
vimp-server.exe --cfg ..\server.cfg
pause
