@echo off
setlocal
cd /d "%~dp0"

set "DST=C:\Users\Wesley\AppData\Local\CNF-Larp-AMD\mods"

tasklist /FI "IMAGENAME eq larp.exe" 2>NUL | find /I "larp.exe" >NUL
if not errorlevel 1 (
    echo ATENCAO: Feche o GTA 6 ^(larp.exe^) antes de atualizar o ViceMP.asi!
    pause
    exit /b 1
)

copy /Y "%~dp0ViceMP.asi" "%DST%\ViceMP.asi" >NUL
if errorlevel 1 (
    echo Erro ao copiar ViceMP.asi para %DST%.
    pause
    exit /b 1
)

echo ViceMP.asi ^(com Splitscreen estilo COD 2019^) instalado com sucesso em:
echo   %DST%\ViceMP.asi
echo Agora abra o GTA 6 pelo Larp-AMD e aperte F8!
pause
exit /b 0
