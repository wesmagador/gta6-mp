@echo off
cd /d "%~dp0"
vimp-server.exe --bind 0.0.0.0:7757 --max 32 --range 2500 --spawn -4085.8,-2375.9,26.8 --name "VI:MP GTA 6 Server" --cfg ..\server.cfg --resources ..\resources
pause
