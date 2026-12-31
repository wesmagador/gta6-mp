@echo off
rem Servidor de teste, so neste PC: 127.0.0.1:7757. Feche esta janela para parar.
cd /d "%~dp0"
if not exist "%~dp0vimp-server.exe" (
  echo Falta o vimp-server.exe nesta pasta. Baixe a pasta server inteira ou veja a quarentena do antivirus.
  pause
  exit /b 1
)
"%~dp0vimp-server.exe" --cfg ..\teste.cfg
pause
