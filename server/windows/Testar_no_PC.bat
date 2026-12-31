@echo off
rem Servidor de teste, so neste PC: 127.0.0.1:7757. Feche esta janela para parar.
cd /d "%~dp0"
vimp-server.exe --cfg ..\teste.cfg
pause
