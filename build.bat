@echo off
setlocal
cd /d "%~dp0"

set "ZIG=D:\Programas\Zip\zig.exe"
set "ZIG_GLOBAL_CACHE_DIR=%~dp0build\zig-global"
set "ZIG_LOCAL_CACHE_DIR=%~dp0build\zig-local"

if not exist build mkdir build
if not exist dist mkdir dist

set "BUILD_WARN=0"

echo [1/4] Gerando sdk\libViceHook.a...
"%ZIG%" dlltool -m i386:x86-64 -d sdk\ViceHook.def -l sdk\libViceHook.a -D ViceHook.dll
if errorlevel 1 exit /b 1

echo [2/4] Compilando dist\DarnerMPServer.exe...
"%ZIG%" c++ -target x86_64-windows-gnu -std=c++17 -O2 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -Wall -Wextra -Wno-unknown-pragmas src\server.cpp -o build\DarnerMPServer.exe -lws2_32
if errorlevel 1 exit /b 1
copy /Y "build\DarnerMPServer.exe" "dist\DarnerMPServer.exe" >nul
if errorlevel 1 (
    echo [AVISO] Nao foi possivel sobrescrever dist\DarnerMPServer.exe ^(feche o servidor se quiser atualizar^).
    set "BUILD_WARN=1"
)

echo [3/4] Compilando dist\ViceMP.asi...
"%ZIG%" c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -DWIN32_LEAN_AND_MEAN -DNOMINMAX -Wall -Wextra -Wno-unknown-pragmas src\client.cpp sdk\libViceHook.a -o build\ViceMP.asi -lws2_32 -luser32 -lgdi32
if errorlevel 1 exit /b 1
copy /Y "build\ViceMP.asi" "dist\ViceMP.asi" >nul
if errorlevel 1 (
    echo [AVISO] Nao foi possivel sobrescrever dist\ViceMP.asi ^(feche o GTA 6 se quiser atualizar^).
    set "BUILD_WARN=1"
)

echo [4/4] Compilando dist\vicemp-server-linux ^(Linux x86_64 estatico^)...
"%ZIG%" c++ -target x86_64-linux-musl -std=c++17 -O2 -static -Wall -Wextra -Wno-unknown-pragmas src\server.cpp -o dist\vicemp-server-linux
if errorlevel 1 exit /b 1

if "%BUILD_WARN%"=="1" (
    echo Build concluido com avisos ^(algum arquivo em uso foi ignorado^).
) else (
    echo Build concluido com sucesso!
)
exit /b 0
