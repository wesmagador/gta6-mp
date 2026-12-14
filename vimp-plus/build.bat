@echo off
setlocal
cd /d "%~dp0"

set "ZIG=D:\Programas\Zip\zig.exe"
set "ZIG_GLOBAL_CACHE_DIR=%~dp0build\zig-global"
set "ZIG_LOCAL_CACHE_DIR=%~dp0build\zig-local"

if not exist build mkdir build
if not exist dist mkdir dist

set "BUILD_WARN=0"

echo [1/2] Gerando sdk\libViceHook.a...
"%ZIG%" dlltool -m i386:x86-64 -d sdk\ViceHook.def -l sdk\libViceHook.a -D ViceHook.dll
if errorlevel 1 exit /b 1

echo [2/2] Compilando dist\ViMPPlus.asi...
"%ZIG%" c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -Wall -Wextra -Wno-unknown-pragmas src\vimp_plus.cpp sdk\libViceHook.a -o build\ViMPPlus.asi -lws2_32 -luser32 -lkernel32 -ladvapi32
if errorlevel 1 exit /b 1
copy /Y "build\ViMPPlus.asi" "dist\ViMPPlus.asi" >nul
if errorlevel 1 (
    echo [AVISO] Nao foi possivel sobrescrever dist\ViMPPlus.asi ^(feche o GTA 6 se quiser atualizar^).
    set "BUILD_WARN=1"
)
if exist "%LOCALAPPDATA%\larp\mods" (
    copy /Y "build\ViMPPlus.asi" "%LOCALAPPDATA%\larp\mods\ViMPPlus.asi" >nul
    if errorlevel 1 (
        echo [AVISO] Nao foi possivel copiar para %LOCALAPPDATA%\larp\mods\ViMPPlus.asi ^(feche o GTA 6 se estiver aberto^).
        set "BUILD_WARN=1"
    ) else (
        echo [OK] Copiado para %LOCALAPPDATA%\larp\mods\ViMPPlus.asi
    )
)

if "%BUILD_WARN%"=="1" (
    echo Build concluido com avisos ^(algum arquivo em uso foi ignorado^).
) else (
    echo Build concluido com sucesso!
)
exit /b 0
